#include "transport/WsServer.h"

namespace transport {
WsServer::WsServer(application::BookingExecutorPool &executor)
    : executor_(executor),
      server_("MoveRelay", QWebSocketServer::NonSecureMode, this) {}

bool WsServer::start(quint16 port) {
  if (!server_.listen(QHostAddress::LocalHost, port))
    return false;
  connect(&server_, &QWebSocketServer::newConnection, this,
          [this] { accept(); });
  publisher_.start(500);
  connect(&publisher_, &QTimer::timeout, this, [this] { publish(); });
  return true;
}

void WsServer::send(QWebSocket *socket, const O &value) {
  if (socket && peers_.contains(socket) &&
      socket->state() == QAbstractSocket::ConnectedState)
    socket->sendTextMessage(
        QString::fromUtf8(QJsonDocument(value).toJson(QJsonDocument::Compact)));
}

void WsServer::accept() {
  auto socket = server_.nextPendingConnection();
  if (!socket)
    return;
  if (peers_.size() >= 32) {
    socket->close(QWebSocketProtocol::CloseCodeNormal, "capacity");
    socket->deleteLater();
    return;
  }
  peers_.insert(socket, Peer{});
  const auto query = QUrlQuery(socket->requestUrl());
  const auto auth = socket->request().rawHeader("Authorization");
  const auto sessionToken = auth.startsWith("Bearer ")
                                ? QString::fromUtf8(auth.mid(7))
                                : query.queryItemValue("token");
  const auto lastEventId = query.queryItemValue("lastEventId").toULongLong();
  QPointer<QWebSocket> guarded(socket);
  connect(socket, &QWebSocket::disconnected, this, [this, socket] {
    peers_.remove(socket);
    socket->deleteLater();
  });
  connect(socket, &QWebSocket::textMessageReceived, this,
          [this, socket](const QString &message) {
            if (!peers_.contains(socket) || !peers_[socket].ready)
              return;
            if (message.size() > 4096) {
              socket->close(QWebSocketProtocol::CloseCodeTooMuchData);
              return;
            }
            const auto request =
                QJsonDocument::fromJson(message.toUtf8()).object();
            if (request["type"] == "ping") {
              send(socket, {{"type", "pong"}});
              return;
            }
            if (request["type"] == "subscribe") {
              peers_[socket].orderId =
                  request["orderId"].toString().toULongLong();
              peers_[socket].date = request["date"].toString();
              send(socket, {{"type", "subscribed"},
                            {"orderId", request["orderId"]},
                            {"date", request["date"]}});
            }
          });
  auto check = new QTimer(socket);
  connect(check, &QTimer::timeout, this, [this, guarded, sessionToken] {
    if (!guarded)
      return;
    executor_.submitSnapshot(
        sessionToken, this, [guarded](const repository::BookingResult &r) {
          if (guarded && r.status == 401)
            guarded->close(QWebSocketProtocol::CloseCodePolicyViolated);
        });
  });
  check->start(15000);
  const auto accepted = executor_.submitSnapshot(
      sessionToken, this,
      [this, guarded, lastEventId](const repository::BookingResult &result) {
        if (!guarded || !peers_.contains(guarded))
          return;
        if (!result.ok) {
          send(guarded, {{"type", "error"},
                         {"code", result.status},
                         {"error", result.error}});
          guarded->close(QWebSocketProtocol::CloseCodePolicyViolated);
          return;
        }
        auto &peer = peers_[guarded];
        peer.userId = result.response["userId"].toString().toULongLong();
        peer.lastEventId = lastEventId;
        send(guarded, {{"type", "snapshot"}, {"data", result.response}});
        replay(guarded);
      });
  if (!accepted) {
    send(socket, {{"type", "error"}, {"code", 503}, {"error", "认证队列已满"}});
    socket->close(QWebSocketProtocol::CloseCodeNormal);
  }
}

void WsServer::replay(QWebSocket *socket) {
  if (!peers_.contains(socket))
    return;
  const auto userId = peers_[socket].userId;
  const auto afterId = peers_[socket].lastEventId;
  QPointer<QWebSocket> guarded(socket);
  const auto accepted = executor_.submitEvents(
      userId, afterId, this,
      [this, guarded](const repository::BookingResult &result) {
        if (!guarded || !peers_.contains(guarded))
          return;
        if (!result.ok) {
          send(guarded, {{"type", "error"},
                         {"code", result.status},
                         {"error", result.error}});
          guarded->close(QWebSocketProtocol::CloseCodeNormal);
          return;
        }
        auto &peer = peers_[guarded];
        for (const auto &value : result.response["events"].toArray()) {
          const auto event = value.toObject();
          peer.lastEventId =
              qMax(peer.lastEventId, event["id"].toString().toULongLong());
          if (visible(peer, event))
            send(guarded, event);
        }
        if (result.response["events"].toArray().size() >= 100) {
          replay(guarded);
          return;
        }
        peer.ready = true;
        send(guarded, {{"type", "ready"},
                       {"lastEventId", QString::number(peer.lastEventId)}});
      });
  if (!accepted) {
    send(socket,
         {{"type", "error"}, {"code", 503}, {"error", "事件回放队列已满"}});
    socket->close(QWebSocketProtocol::CloseCodeNormal);
  }
}

bool WsServer::visible(const Peer &peer, const O &event) const {
  const auto owner = event["ownerId"].toString().toULongLong();
  const auto payload = event["payload"].toObject();
  const auto eventUser = payload["userId"].toString().toULongLong();
  const auto helper = payload["helperId"].toString().toULongLong();
  if (owner != peer.userId && eventUser != peer.userId &&
      helper != peer.userId &&
      !payload["participants"].toArray().contains(QString::number(peer.userId)))
    return false;
  if (peer.orderId && event["orderId"].toString().toULongLong() != peer.orderId)
    return false;
  if (!peer.date.isEmpty()) {
    const auto order = payload["order"].toObject();
    const auto date = order["date"].toString().isEmpty()
                          ? payload["date"].toString()
                          : order["date"].toString();
    if (!date.isEmpty() && date != peer.date)
      return false;
  }
  return true;
}

void WsServer::publish() {
  if (publishPending_)
    return;
  publishPending_ = true;
  const auto accepted = executor_.submitEvents(
      0, publishedThrough_, this,
      [this](const repository::BookingResult &result) {
        publishPending_ = false;
        if (!result.ok)
          return;
        auto latest = publishedThrough_;
        for (const auto &value : result.response["events"].toArray()) {
          const auto event = value.toObject();
          const auto id = event["id"].toString().toULongLong();
          latest = qMax(latest, id);
          for (auto socket : peers_.keys()) {
            auto &peer = peers_[socket];
            if (peer.ready && id > peer.lastEventId && visible(peer, event)) {
              peer.lastEventId = id;
              send(socket, event);
            }
          }
        }
        if (latest == publishedThrough_)
          return;
        publishedThrough_ = latest;
        const auto marked = executor_.submitMarkPublished(
            latest, this, [](const repository::BookingResult &) {});
        if (!marked)
          publishedThrough_ = latest;
      });
  if (!accepted)
    publishPending_ = false;
}
} // namespace transport
