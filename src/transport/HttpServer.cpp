#include "transport/HttpServer.h"

namespace transport {
namespace {
QByteArray json(const O &value) {
  return QJsonDocument(value).toJson(QJsonDocument::Compact);
}
QByteArray reason(int status) {
  static const QHash<int, QByteArray> reasons{{200, "OK"},
                                              {201, "Created"},
                                              {204, "No Content"},
                                              {400, "Bad Request"},
                                              {401, "Unauthorized"},
                                              {403, "Forbidden"},
                                              {404, "Not Found"},
                                              {409, "Conflict"},
                                              {413, "Payload Too Large"},
                                              {429, "Too Many Requests"},
                                              {500, "Internal Server Error"},
                                              {503, "Service Unavailable"}};
  return reasons.value(status, "Error");
}
QString token(const HttpServer::Request &request) {
  const auto authorization = request.headers.value("authorization");
  return authorization.startsWith("Bearer ")
             ? QString::fromUtf8(authorization.mid(7).trimmed())
             : QString();
}
quint64 numeric(const QString &value, bool *ok = nullptr) {
  bool valid = false;
  const auto result = value.toULongLong(&valid);
  if (ok)
    *ok = valid;
  return valid ? result : 0;
}
// Only fixed route families and UUIDs are allowed into diagnostics.
void traceHttp(QTcpSocket *socket, int status, qint64 ms) {
  const auto path = qEnvironmentVariable("MOVERELAY_HTTP_LOG");
  if (path.isEmpty()) return;
  QFile log(path);
  if (log.size() >= 2 * 1024 * 1024) {
    const auto previous = path + ".1";
    if (QFile::exists(previous) && !QFile::remove(previous)) return;
    if (!log.rename(previous)) return;
    log.setFileName(path);
  }
  if (!log.open(QIODevice::WriteOnly | QIODevice::Append)) return;
  log.write(json({{"utc", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                  {"requestId", socket->property("trace").toString()},
                  {"route", socket->property("family").toString()},
                  {"status", status}, {"elapsedMs", double(ms)}}) + '\n');
}
} // namespace

HttpServer::HttpServer(application::BookingExecutorPool &executor)
    : executor_(executor) {}

bool HttpServer::start(quint16 port) {
  if (!listen(QHostAddress::LocalHost, port))
    return false;
  connect(this, &QTcpServer::newConnection, this, [this] {
    auto socket = nextPendingConnection();
    if (!socket)
      return;
    if (buffers_.size() >= 256) {
      ++rejected_;
      socket->abort();
      socket->deleteLater();
      return;
    }
    buffers_[socket].clear();
    socket->setProperty("trace", QUuid::createUuid().toString(QUuid::WithoutBraces));
    socket->setProperty("family", "other");
    socket->setReadBufferSize(131072);
    connect(socket, &QTcpSocket::readyRead, this,
            [this, socket] { receive(socket); });
    connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
      latency_.remove(socket);
      buffers_.remove(socket);
      socket->deleteLater();
    });
    QTimer::singleShot(10000, socket, [this, socket] {
      if (socket->state() == QAbstractSocket::ConnectedState) {
        ++timedOut_;
        traceHttp(socket, 408, latency_.contains(socket) ? latency_[socket].elapsed() : 10000);
        socket->abort();
      }
    });
  });
  return true;
}

void HttpServer::receive(QTcpSocket *socket) {
  if (!buffers_.contains(socket) || socket->property("dispatched").toBool())
    return;
  if (!latency_.contains(socket))
    latency_[socket].start();
  auto &buffer = buffers_[socket];
  buffer += socket->readAll();
  const auto headerEnd = buffer.indexOf("\r\n\r\n");
  if (headerEnd > 16384)
    return respondError(socket, 413, "请求头过大");
  if (headerEnd < 0) {
    if (buffer.size() > 16384)
      respondError(socket, 413, "请求头过大");
    return;
  }
  auto lines = buffer.left(headerEnd).split('\n');
  if (lines.isEmpty())
    return respondError(socket, 400, "HTTP 请求无效");
  const auto first =
      QString::fromLatin1(lines.takeFirst()).trimmed().split(' ');
  if (first.size() != 3)
    return respondError(socket, 400, "HTTP 请求行无效");
  Request request;
  request.method = first[0];
  request.url = QUrl::fromEncoded(first[1].toLatin1());
  static const QRegularExpression family(
      "^/api/v1/(users|sessions|slots|orders|dashboard|notifications|events|tickets)(?:/|$)");
  const auto match = family.match(request.url.path());
  if (match.hasMatch()) socket->setProperty("family", match.captured(1));
  for (const auto &line : lines) {
    const auto colon = line.indexOf(':');
    if (colon <= 0)
      return respondError(socket, 400, "无效请求头");
    auto key = line.left(colon).trimmed().toLower();
    if (request.headers.contains(key) &&
        (key == "content-length" || key == "authorization" ||
         key == "idempotency-key" || key == "x-request-id"))
      return respondError(socket, 400, "关键请求头重复");
    request.headers[line.left(colon).trimmed().toLower()] =
        line.mid(colon + 1).trimmed();
  }
  if (request.headers.contains("transfer-encoding") &&
      request.headers["transfer-encoding"].toLower() != "identity")
    return respondError(socket, 400, "暂不支持分块请求体");
  bool lengthOk = false;
  const auto length =
      request.headers.value("content-length", "0").toUInt(&lengthOk);
  if (!lengthOk || length > 65536)
    return respondError(socket, 413, "请求体过大或 Content-Length 无效");
  if (buffer.size() < headerEnd + 4 + static_cast<int>(length))
    return;
  const auto body = buffer.mid(headerEnd + 4, static_cast<int>(length));
  buffer.clear();
  if (!body.isEmpty()) {
    QJsonParseError error{};
    const auto document = QJsonDocument::fromJson(body, &error);
    if (error.error != QJsonParseError::NoError || !document.isObject())
      return respondError(socket, 400, "请求体必须是 JSON 对象");
    request.body = document.object();
  }
  const QUuid supplied(QString::fromLatin1(request.headers.value("x-request-id")));
  if (!supplied.isNull())
    socket->setProperty("trace", supplied.toString(QUuid::WithoutBraces));
  socket->setProperty("dispatched", true);
  route(socket, request);
}

void HttpServer::respond(QTcpSocket *socket,
                         const repository::BookingResult &result,
                         const QString &requestId) {
  if (!socket)
    return;
  socket->setProperty("dispatched", true);
  if (latency_.contains(socket)) {
    auto ms = latency_.take(socket).elapsed();
    ++completed_;
    traceHttp(socket, result.status, ms);
    if (ms >= 1000)
      ++slow_;
    if (result.status >= 500)
      ++errors_;
    if (result.status == 429 || result.status == 503)
      ++rejected_;
    if (ms >= 1000 || result.status >= 500)
      qWarning() << "HTTP status" << result.status << "elapsed_ms" << ms
                 << "request" << QUuid(requestId).toString();
  }
  auto payload = result.response;
  if (!result.ok) {
    payload = O{{"error", result.error}, {"code", result.status}};
  }
  if (!requestId.isEmpty())
    payload["requestId"] = requestId;
  const auto content = json(payload);
  socket->write(
      "HTTP/1.1 " + QByteArray::number(result.status) + " " +
      reason(result.status) +
      "\r\nContent-Type: application/json; charset=utf-8\r\nContent-Length: " +
      QByteArray::number(content.size()) +
      "\r\nX-Request-Id: " + socket->property("trace").toByteArray() +
      "\r\nConnection: close\r\nCache-Control: no-store\r\n"
      "Access-Control-Allow-Headers: "
      "Authorization,Content-Type,Idempotency-Key,X-Request-Id\r\n"
      "Access-Control-Allow-Methods: GET,POST,DELETE,OPTIONS\r\n\r\n" +
      content);
  socket->flush();
  socket->disconnectFromHost();
}

void HttpServer::respondError(QTcpSocket *socket, int status,
                              const QString &message,
                              const QString &requestId) {
  respond(socket, {false, status, message, {}}, requestId);
}

bool HttpServer::allowAuthAttempt(const QString &key) {
  const auto now = QDateTime::currentDateTime();
  if (authAttempts_.size() >= 256) {
    for (auto i = authAttempts_.begin(); i != authAttempts_.end();) {
      if (i.value().second.msecsTo(now) > 60000)
        i = authAttempts_.erase(i);
      else
        ++i;
    }
    if (authAttempts_.size() >= 256 && !authAttempts_.contains(key))
      return false;
  }
  auto &attempt = authAttempts_[key];
  if (!attempt.second.isValid() || attempt.second.msecsTo(now) > 60000) {
    attempt.first = 0;
    attempt.second = now;
  }
  if (attempt.first >= 5)
    return false;
  ++attempt.first;
  return true;
}

void HttpServer::authorize(QTcpSocket *socket, const Request &request,
                           std::function<void(quint64)> next) {
  const auto sessionToken = token(request);
  if (sessionToken.isEmpty())
    return respondError(socket, 401, "缺少 Bearer 会话");
  QPointer<QTcpSocket> guarded(socket);
  const auto accepted = executor_.submitSnapshot(
      sessionToken, this,
      [this, guarded,
       next = std::move(next)](const repository::BookingResult &result) {
        if (!guarded)
          return;
        if (!result.ok)
          return respondError(guarded, result.status, result.error);
        next(result.response["userId"].toString().toULongLong());
      });
  if (!accepted)
    respondError(socket, 503, "会话校验队列已满");
}

void HttpServer::route(QTcpSocket *socket, const Request &request) {
  const auto path = request.url.path();
  if (request.method == "GET" && path == "/metrics") {
    QByteArray body;
    auto metric = [&](QByteArray name, quint64 value, QByteArray type = "counter") {
      name.prepend("moverelay_http_");
      body += "# TYPE " + name + " " + type + "\n" + name + " " + QByteArray::number(value) + "\n";
    };
    metric("connections", buffers_.size(), "gauge");
    metric("completed_total", completed_);
    metric("server_errors_total", errors_);
    metric("slow_total", slow_);
    metric("rejected_total", rejected_);
    metric("timeouts_total", timedOut_);
    socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain; version=0.0.4\r\n"
                  "Connection: close\r\nContent-Length: " + QByteArray::number(body.size()) +
                  "\r\n\r\n" + body);
    socket->disconnectFromHost();
    return;
  }
  if (request.method == "GET" && path == "/health/live") {
    O metrics{{"live", true},
              {"connections", buffers_.size()},
              {"completed", double(completed_)},
              {"serverErrors", double(errors_)},
              {"rejected", double(rejected_)},
              {"slow", double(slow_)},
              {"timeouts", double(timedOut_)}};
    return respond(socket, {true, 200, {}, metrics});
  }
  if (request.method == "POST" &&
      (path == "/api/v1/users" || path == "/api/v1/sessions")) {
    static QQueue<qint64> recent;
    auto now = QDateTime::currentMSecsSinceEpoch();
    while (!recent.isEmpty() && recent.head() < now - 60000)
      recent.dequeue();
    if (recent.size() >= 60)
      return respondError(socket, 429, "请稍后重试");
    recent.enqueue(now);
  }
  if (request.method == "OPTIONS")
    return respond(socket, {true, 204, {}, {}});
  if (!path.startsWith("/api/v1"))
    return respondError(socket, 404, "接口不存在");
  const auto requestId =
      QString::fromUtf8(request.headers.value("x-request-id"));
  QPointer<QTcpSocket> guarded(socket);
  const auto authCallback =
      [this, guarded, requestId](const repository::BookingResult &result) {
        if (guarded)
          respond(guarded, result, requestId);
      };
  if (request.method == "POST" && path == "/api/v1/users") {
    const auto login = request.body["loginName"].toString().trimmed();
    if (!allowAuthAttempt(socket->peerAddress().toString() +
                          ":register:" + login))
      return respondError(socket, 429, "注册尝试过于频繁");
    repository::AuthRequest auth;
    auth.operation = "register";
    auth.loginName = login;
    auth.displayName = request.body["displayName"].toString();
    auth.password = request.body["password"].toString();
    auth.role = request.body["role"].toString();
    if (!executor_.submitAuth(auth, this, authCallback))
      return respondError(socket, 503, "注册队列已满", requestId);
    return;
  }
  if (request.method == "POST" && path == "/api/v1/sessions") {
    const auto login = request.body["loginName"].toString().trimmed();
    if (!allowAuthAttempt(socket->peerAddress().toString() + ":login:" + login))
      return respondError(socket, 429, "登录尝试过于频繁");
    repository::AuthRequest auth;
    auth.operation = "login";
    auth.role = request.body["role"].toString();
    auth.loginName = login;
    auth.password = request.body["password"].toString();
    if (!executor_.submitAuth(auth, this, authCallback))
      return respondError(socket, 503, "登录队列已满", requestId);
    return;
  }
  if (request.method == "GET" && path == "/api/v1/slots") {
    const auto date = QUrlQuery(request.url).queryItemValue("date");
    if (!executor_.submitInventory(date, this, authCallback))
      return respondError(socket, 503, "库存查询队列已满", requestId);
    return;
  }

  authorize(
      socket, request,
      [this, socket, request, requestId, path](quint64 userId) {
        QPointer<QTcpSocket> guarded(socket);
        const auto callback = [this, guarded, requestId](
                                  const repository::BookingResult &result) {
          if (guarded)
            respond(guarded, result, requestId);
        };
        if (request.method == "GET" && path == "/api/v1/dashboard") {
          if (!executor_.submitSnapshot(token(request), this, callback))
            respondError(guarded, 503, "服务繁忙", requestId);
          return;
        }
        if (request.method == "DELETE" && path == "/api/v1/sessions/current") {
          repository::AuthRequest auth;
          auth.operation = "logout";
          auth.token = token(request);
          if (!executor_.submitAuth(auth, this, callback))
            respondError(guarded, 503, "退出队列已满", requestId);
          return;
        }
        if (request.method == "GET" && path == "/api/v1/notifications") {
          const auto before =
              QUrlQuery(request.url).queryItemValue("beforeId").toULongLong();
          if (!executor_.submitNotifications(userId, before, this, callback))
            respondError(guarded, 503, "通知查询队列已满", requestId);
          return;
        }
        if (request.method == "GET" && path == "/api/v1/events") {
          const auto after = QUrlQuery(request.url)
                                 .queryItemValue("lastEventId")
                                 .toULongLong();
          if (!executor_.submitEvents(userId, after, this, callback))
            respondError(guarded, 503, "事件查询队列已满", requestId);
          return;
        }
        auto key = QString::fromUtf8(request.headers.value("idempotency-key"));
        auto operationId = requestId.isEmpty() ? key : requestId;
        if (request.method == "POST" && path == "/api/v1/orders") {
          if (QUuid(key).isNull() || QUuid(operationId).isNull())
            return respondError(guarded, 400, "写操作需要有效 Idempotency-Key");
          repository::BookingRequest booking;
          booking.userId = userId;
          booking.date = request.body["date"].toString();
          booking.from = request.body["from"].toInt(-1);
          booking.to = request.body["to"].toInt(-1);
          booking.slot = request.body["slot"].toInt(-1);
          booking.extras = request.body;
          booking.durationSlots = request.body["durationSlots"].toInt(1);
          booking.needHelper = request.body["need"].toBool();
          booking.requestId = operationId;
          booking.idempotencyKey = key;
          if (!executor_.submit(booking, this, callback))
            respondError(guarded, 503, "预约队列已满", operationId);
          return;
        }
        static const QRegularExpression orderRoute(
            "^/api/v1/orders/(\\d+)(?:/"
            "(cancel|pickup|return|helpers|reschedule|confirm|message|rate|"
            "withdraw|recruit|handoff|read|device|report|appeal|resolve|pass|"
            "history))?$");
        const auto match = orderRoute.match(path);
        if (!match.hasMatch())
          return respondError(guarded, 404, "接口不存在", operationId);
        bool idOk = false;
        const auto orderId = match.captured(1).toULongLong(&idOk);
        if (!idOk || !orderId)
          return respondError(guarded, 400, "订单编号无效", operationId);
        const auto action = match.captured(2);
        if (request.method == "GET" && action.isEmpty()) {
          if (!executor_.submitOrder(userId, orderId, this, callback))
            respondError(guarded, 503, "订单查询队列已满", operationId);
          return;
        }
        if (action == "reschedule" && request.method == "POST") {
          if (QUuid(key).isNull() || QUuid(operationId).isNull())
            return respondError(guarded, 400, "写操作需要有效 Idempotency-Key");
          repository::BookingRequest booking;
          booking.userId = userId;
          booking.date = request.body["date"].toString();
          booking.from = request.body["from"].toInt(-1);
          booking.to = request.body["to"].toInt(-1);
          booking.slot = request.body["slot"].toInt(-1);
          booking.extras = request.body;
          booking.durationSlots = request.body["durationSlots"].toInt(1);
          booking.needHelper = request.body["need"].toBool();
          booking.requestId = operationId;
          booking.idempotencyKey = key;
          if (!executor_.submitReschedule(orderId, booking, this, callback))
            respondError(guarded, 503, "改期队列已满", operationId);
          return;
        }
        if (QUuid(key).isNull() || QUuid(operationId).isNull())
          return respondError(guarded, 400, "写操作需要有效 Idempotency-Key");
        repository::OrderMutation mutation;
        mutation.userId = userId;
        mutation.orderId = orderId;
        mutation.extras = request.body;
        mutation.requestId = operationId;
        mutation.idempotencyKey = key;
        if (action == "cancel" && request.method == "POST") {
          if (!executor_.submitCancel(mutation, this, callback))
            respondError(guarded, 503, "取消队列已满", operationId);
          return;
        }
        if ((action == "pickup" || action == "return" || action == "confirm" ||
             action == "message" || action == "rate" || action == "withdraw" ||
             action == "recruit" || action == "handoff" || action == "read" ||
             action == "device" || action == "report" || action == "appeal" ||
             action == "resolve" || action == "pass" || action == "history") &&
            request.method == "POST") {
          mutation.operation = action;
          if (!executor_.submitMutation(mutation, this, callback))
            respondError(guarded, 503, "订单操作队列已满", operationId);
          return;
        }
        if (action == "helpers" &&
            (request.method == "POST" || request.method == "DELETE")) {
          mutation.operation = request.method == "POST" ? "help" : "leave";
          if (!executor_.submitMutation(mutation, this, callback))
            respondError(guarded, 503, "助搬操作队列已满", operationId);
          return;
        }
        respondError(guarded, 404, "接口不存在", operationId);
      });
}
} // namespace transport
