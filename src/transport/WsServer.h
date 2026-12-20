#pragma once
#include "../application/BookingExecutor.h"
#include <QtWebSockets>

namespace transport {
class WsServer final : public QObject {
public:
  explicit WsServer(application::BookingExecutorPool &executor);
  bool start(quint16 port);

private:
  struct Peer {
    quint64 userId = 0;
    quint64 lastEventId = 0;
    quint64 orderId = 0;
    QString date;
    bool ready = false;
  };

  void accept();
  void replay(QWebSocket *socket);
  void publish();
  bool visible(const Peer &peer, const O &event) const;
  void send(QWebSocket *socket, const O &value);

  application::BookingExecutorPool &executor_;
  QWebSocketServer server_;
  QHash<QWebSocket *, Peer> peers_;
  QTimer publisher_;
  quint64 publishedThrough_ = 0;
  bool publishPending_ = false;
};
} // namespace transport
