#include "application/BookingExecutor.h"
#include "transport/HttpServer.h"
#include "transport/WsServer.h"
#include <QtNetwork>

namespace {
QByteArray json(const O &value) {
  return QJsonDocument(value).toJson(QJsonDocument::Compact);
}

class Hub final : public QTcpServer {
public:
  Hub(infrastructure::MySqlConfig config, int workers)
      : executor_(std::move(config), workers, 64) {}

  application::BookingExecutorPool &executor() { return executor_; }

  bool start(quint16 port) {
    if (!listen(QHostAddress::LocalHost, port))
      return false;
    connect(this, &QTcpServer::newConnection, this, [this] {
      auto socket = nextPendingConnection();
      if (!socket)
        return;
      if (peers_.size() >= 32) {
        socket->abort();
        socket->deleteLater();
        return;
      }
      peers_.insert(socket, Peer{});
      socket->setReadBufferSize(16384);
      connect(socket, &QTcpSocket::readyRead, this,
              [this, socket] { receive(socket); });
      connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
        peers_.remove(socket);
        socket->deleteLater();
      });
      QTimer::singleShot(5000, socket, [this, socket] {
        if (peers_.contains(socket) && !peers_[socket].userId) {
          sendError(socket, 401, "会话握手超时");
          socket->disconnectFromHost();
        }
      });
    });
    heartbeat_.start(15000);
    connect(&heartbeat_, &QTimer::timeout, this, [this] {
      for (auto socket : peers_.keys())
        if (peers_[socket].userId)
          send(socket, {{"event", "ping"}});
    });
    return true;
  }

private:
  struct Peer {
    quint64 userId = 0;
    QString token;
    bool pending = false;
  };

  void send(QTcpSocket *socket, O value) {
    if (!socket || !peers_.contains(socket))
      return;
    if (socket->bytesToWrite() > 2000000) {
      socket->abort();
      return;
    }
    socket->write(json(value) + "\n");
  }

  void sendError(QTcpSocket *socket, int status, const QString &message,
                 const QString &requestId = {}) {
    O response{{"error", message}, {"code", status}};
    if (!requestId.isEmpty())
      response["requestId"] = requestId;
    send(socket, response);
  }

  void snapshot(QTcpSocket *socket) {
    if (!peers_.contains(socket))
      return;
    auto &peer = peers_[socket];
    if (!peer.userId || peer.pending)
      return;
    peer.pending = true;
    QPointer<QTcpSocket> guarded(socket);
    const auto accepted = executor_.submitSnapshot(
        peer.token, this,
        [this, guarded](const repository::BookingResult &result) {
          if (!guarded || !peers_.contains(guarded))
            return;
          auto &current = peers_[guarded];
          current.pending = false;
          if (!result.ok) {
            sendError(guarded, result.status, result.error);
            if (result.status == 401)
              guarded->disconnectFromHost();
            return;
          }
          send(guarded, result.response);
        });
    if (!accepted) {
      peer.pending = false;
      sendError(socket, 503, "快照队列已满，请稍后重试");
    }
  }

  void broadcast() {
    for (auto socket : peers_.keys())
      snapshot(socket);
  }

  void authenticate(QTcpSocket *socket, const O &request) {
    auto &peer = peers_[socket];
    if (peer.pending)
      return;
    const auto token = request["token"].toString();
    if (QUuid(token).isNull()) {
      sendError(socket, 401, "会话无效或已过期");
      socket->disconnectFromHost();
      return;
    }
    peer.token = token;
    peer.pending = true;
    QPointer<QTcpSocket> guarded(socket);
    const auto accepted = executor_.submitSnapshot(
        token, this, [this, guarded](const repository::BookingResult &result) {
          if (!guarded || !peers_.contains(guarded))
            return;
          auto &current = peers_[guarded];
          current.pending = false;
          if (!result.ok) {
            sendError(guarded, result.status, result.error);
            guarded->disconnectFromHost();
            return;
          }
          current.userId = result.response["userId"].toString().toULongLong();
          send(guarded, result.response);
        });
    if (!accepted) {
      peer.pending = false;
      sendError(socket, 503, "认证队列已满，请稍后重试");
    }
  }

  void handle(QTcpSocket *socket, const O &request) {
    if (!peers_.contains(socket))
      return;
    const auto operation = request["op"].toString();
    if (!peers_[socket].userId &&
        (operation == "register" || operation == "login")) {
      const auto login = request["loginName"].toString().trimmed();
      const auto throttleKey =
          socket->peerAddress().toString() + ":" + operation + ":" + login;
      if (!allowAuthAttempt(throttleKey))
        return sendError(socket, 429, "认证尝试过于频繁，请稍后重试");
      repository::AuthRequest auth;
      auth.operation = operation;
      auth.loginName = login;
      auth.displayName = request["displayName"].toString();
      auth.password = request["password"].toString();
      auth.role = request["role"].toString("student");
      const auto requestId = request["requestId"].toString(
          QUuid::createUuid().toString(QUuid::WithoutBraces));
      QPointer<QTcpSocket> guarded(socket);
      const auto accepted = executor_.submitAuth(
          auth, this,
          [this, guarded, requestId](const repository::BookingResult &result) {
            if (!guarded)
              return;
            if (!result.ok)
              return sendError(guarded, result.status, result.error, requestId);
            auto response = result.response;
            response["accepted"] = true;
            response["requestId"] = requestId;
            send(guarded, response);
          });
      if (!accepted)
        sendError(socket, 503, "认证队列已满，请稍后重试", requestId);
      return;
    }
    if (!peers_[socket].userId)
      return authenticate(socket, request);
    if (operation == "register" || operation == "login")
      return sendError(socket, 400, "当前会话已登录");
    if (request.contains("protocolVersion") &&
        request["protocolVersion"].toInt() != 1)
      return sendError(socket, 400, "不支持的协议版本",
                       request["requestId"].toString());
    const auto key = request["key"].toString();
    auto requestId = request["requestId"].toString();
    if (requestId.isEmpty())
      requestId = key;
    if (QUuid(key).isNull() || QUuid(requestId).isNull())
      return sendError(socket, 400, "缺少有效的 key 或 requestId", requestId);
    QPointer<QTcpSocket> guarded(socket);
    const auto callback = [this, guarded,
                           requestId](const repository::BookingResult &result) {
      if (!result.ok) {
        if (guarded)
          sendError(guarded, result.status, result.error, requestId);
        return;
      }
      if (guarded) {
        auto response = result.response;
        response["requestId"] = requestId;
        response["accepted"] = true;
        send(guarded, response);
      }
      broadcast();
    };
    if (operation == "logout") {
      repository::AuthRequest auth;
      auth.operation = "logout";
      auth.token = peers_[socket].token;
      const auto accepted = executor_.submitAuth(
          auth, this,
          [this, guarded, requestId](const repository::BookingResult &result) {
            if (!guarded)
              return;
            if (!result.ok)
              return sendError(guarded, result.status, result.error, requestId);
            auto response = result.response;
            response["accepted"] = true;
            response["requestId"] = requestId;
            send(guarded, response);
            guarded->disconnectFromHost();
          });
      if (!accepted)
        sendError(socket, 503, "退出队列已满，请稍后重试", requestId);
      return;
    }
    if (operation == "slots") {
      const auto date = request["date"].toString();
      const auto accepted = executor_.submitInventory(
          date, this,
          [this, guarded, requestId](const repository::BookingResult &result) {
            if (!guarded)
              return;
            if (!result.ok)
              return sendError(guarded, result.status, result.error, requestId);
            auto response = result.response;
            response["requestId"] = requestId;
            response["accepted"] = true;
            send(guarded, response);
          });
      if (!accepted)
        sendError(socket, 503, "库存查询队列已满，请稍后重试", requestId);
      return;
    }
    static const QHash<QString, QString> mutations{
        {"start", "pickup"},      {"finish", "return"},
        {"help", "help"},         {"leave", "leave"},
        {"confirm", "confirm"},   {"message", "message"},
        {"rate", "rate"},         {"read", "read"},
        {"device", "device"},     {"report", "report"},
        {"appeal", "appeal"},     {"resolve", "resolve"},
        {"pass", "pass"},         {"history", "history"},
        {"withdraw", "withdraw"}, {"recruit", "recruit"},
        {"handoff", "handoff"}};
    if (mutations.contains(operation)) {
      repository::OrderMutation mutation;
      mutation.userId = peers_[socket].userId;
      bool idOk = false;
      mutation.orderId = request["id"].toVariant().toULongLong(&idOk);
      if (!idOk || !mutation.orderId)
        return sendError(socket, 400, "订单编号无效", requestId);
      mutation.operation = mutations[operation];
      mutation.extras = request;
      mutation.requestId = requestId;
      mutation.idempotencyKey = key;
      if (!executor_.submitMutation(mutation, this, callback))
        sendError(socket, 503, "订单操作队列已满，请稍后重试", requestId);
      return;
    }
    if (operation == "book" || operation == "reschedule") {
      repository::BookingRequest booking;
      booking.userId = peers_[socket].userId;
      booking.date = request["date"].toString();
      booking.from = request["from"].toInt(-1);
      booking.to = request["to"].toInt(-1);
      booking.slot = request["slot"].toInt(-1);
      booking.extras = request;
      booking.durationSlots = request["durationSlots"].toInt(1);
      booking.needHelper = request["need"].toBool();
      booking.requestId = requestId;
      booking.idempotencyKey = key;
      if (operation == "reschedule") {
        bool idOk = false;
        const auto orderId = request["id"].toVariant().toULongLong(&idOk);
        if (!idOk || !orderId)
          return sendError(socket, 400, "订单编号无效", requestId);
        if (!executor_.submitReschedule(orderId, booking, this, callback))
          sendError(socket, 503, "改期队列已满，请稍后重试", requestId);
      } else if (!executor_.submit(booking, this, callback))
        sendError(socket, 503, "预约队列已满，请稍后重试", requestId);
      return;
    }
    if (operation == "cancel") {
      repository::OrderMutation cancellation;
      cancellation.userId = peers_[socket].userId;
      bool idOk = false;
      cancellation.orderId = request["id"].toVariant().toULongLong(&idOk);
      if (!idOk || !cancellation.orderId)
        return sendError(socket, 400, "订单编号无效", requestId);
      cancellation.extras = request;
      cancellation.requestId = requestId;
      cancellation.idempotencyKey = key;
      if (!executor_.submitCancel(cancellation, this, callback))
        sendError(socket, 503, "取消队列已满，请稍后重试", requestId);
      return;
    }
    sendError(socket, 400, "不支持的操作", requestId);
  }

  bool allowAuthAttempt(const QString &key) {
    auto &attempt = authAttempts_[key];
    const auto now = QDateTime::currentDateTime();
    if (!attempt.second.isValid() || attempt.second.msecsTo(now) > 60000) {
      attempt.first = 0;
      attempt.second = now;
    }
    if (attempt.first >= 5)
      return false;
    ++attempt.first;
    return true;
  }

  void receive(QTcpSocket *socket) {
    while (socket->canReadLine() && peers_.contains(socket)) {
      const auto line = socket->readLine();
      QJsonParseError error{};
      const auto document = QJsonDocument::fromJson(line, &error);
      if (error.error != QJsonParseError::NoError || !document.isObject()) {
        sendError(socket, 400, "NDJSON 必须是单行 JSON 对象");
        continue;
      }
      handle(socket, document.object());
    }
    if (socket->bytesAvailable() >= 16384) {
      sendError(socket, 400, "单帧超过 16 KiB");
      socket->abort();
    }
  }

  application::BookingExecutorPool executor_;
  QHash<QTcpSocket *, Peer> peers_;
  QHash<QString, QPair<int, QDateTime>> authAttempts_;
  QTimer heartbeat_;
};
} // namespace

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  const auto config = infrastructure::MySqlConfig::fromEnvironment();
  if (config.password.isEmpty() &&
      !qEnvironmentVariableIsSet("MOVERELAY_DB_ALLOW_EMPTY_PASSWORD")) {
    QTextStream(stderr) << "MOVERELAY_DB_PASSWORD is not configured\n";
    return 2;
  }
  const auto arguments = app.arguments();
  const auto port =
      arguments.size() > 1 ? arguments[1].toUShort() : quint16(37842);
  const auto workers = qEnvironmentVariableIntValue("MOVERELAY_DB_WORKERS");
  Hub hub(config, workers > 0 ? workers : 2);
  if (!port || !hub.start(port)) {
    QTextStream(stderr) << "Could not listen on 127.0.0.1:" << port << "\n";
    return 3;
  }
  const auto httpPort = qEnvironmentVariableIntValue("MOVERELAY_HTTP_PORT");
  const auto wsPort = qEnvironmentVariableIntValue("MOVERELAY_WS_PORT");
  transport::HttpServer http(hub.executor());
  transport::WsServer webSocket(hub.executor());
  if (!http.start(httpPort > 0 ? httpPort : 8080) ||
      !webSocket.start(wsPort > 0 ? wsPort : 37843)) {
    QTextStream(stderr)
        << "Could not start HTTP/WebSocket loopback listeners\n";
    return 4;
  }
  QTextStream(stdout) << "MoveRelay MySQL service: NDJSON=127.0.0.1:" << port
                      << ", HTTP=127.0.0.1:" << (httpPort > 0 ? httpPort : 8080)
                      << ", WS=127.0.0.1:" << (wsPort > 0 ? wsPort : 37843)
                      << "\n";
  QThread maintenance;
  QObject worker;
  worker.moveToThread(&maintenance);
  QTimer scan;
  scan.setInterval(5000);
  std::atomic<bool> scanning{false};
  QObject::connect(&scan, &QTimer::timeout, &app, [&] {
    if (scanning.exchange(true))
      return;
    QMetaObject::invokeMethod(
        &worker,
        [&] {
          infrastructure::MySqlConnection c(config);
          if (c.open()) {
            auto due = c.execute(
                "SELECT o.id,o.user_id FROM orders o LEFT JOIN waitlist w ON "
                "w.order_id=o.id WHERE (o.state IN ('booked','waitlisted') AND "
                "o.pickup_deadline<=UTC_TIMESTAMP()) OR (o.state='confirming' "
                "AND w.confirm_deadline<=UTC_TIMESTAMP()) ORDER BY "
                "o.pickup_deadline LIMIT 32");
            for (auto row : due.rows) {
              repository::OrderMutation m;
              m.expiry = true;
              m.userId = row[1].toULongLong();
              m.orderId = row[0].toULongLong();
              m.operation = "expire";
              m.requestId = m.idempotencyKey =
                  QUuid::createUuid().toString(QUuid::WithoutBraces);
              QMetaObject::invokeMethod(
                  &app,
                  [&, m] {
                    hub.executor().submitCancel(m, &app, [](const auto &) {});
                  },
                  Qt::QueuedConnection);
            }
          }
          scanning = false;
        },
        Qt::QueuedConnection);
  });
  maintenance.start();
  scan.start();
  int rc = app.exec();
  maintenance.quit();
  maintenance.wait();
  return rc;
}
