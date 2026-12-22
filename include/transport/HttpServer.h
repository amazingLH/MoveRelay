#pragma once
#include "application/BookingExecutor.h"
#include <QtNetwork>

namespace transport {
class HttpServer final : public QTcpServer {
public:
  explicit HttpServer(application::BookingExecutorPool &executor);
  bool start(quint16 port);

  struct Request {
    QString method;
    QUrl url;
    QHash<QByteArray, QByteArray> headers;
    O body;
  };

private:
  void receive(QTcpSocket *socket);
  void route(QTcpSocket *socket, const Request &request);
  void authorize(QTcpSocket *socket, const Request &request,
                 std::function<void(quint64)> next);
  void respond(QTcpSocket *socket, const repository::BookingResult &result,
               const QString &requestId = {});
  void respondError(QTcpSocket *socket, int status, const QString &message,
                    const QString &requestId = {});
  bool allowAuthAttempt(const QString &key);

  application::BookingExecutorPool &executor_;
  QHash<QTcpSocket *, QByteArray> buffers_;
  QHash<QTcpSocket *, QElapsedTimer> latency_;
  quint64 completed_=0, rejected_=0, errors_=0, slow_=0, timedOut_=0;
  QHash<QString, QPair<int, QDateTime>> authAttempts_;
};
} // namespace transport
