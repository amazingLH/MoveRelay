#pragma once
#include "../repository/BookingRepository.h"
#include <QObject>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace application {
using BookingCallback = std::function<void(const repository::BookingResult &)>;

class BookingExecutorPool {
public:
  explicit BookingExecutorPool(infrastructure::MySqlConfig config,
                               int workerCount = 2, int queueCapacity = 64);
  ~BookingExecutorPool();
  BookingExecutorPool(const BookingExecutorPool &) = delete;
  BookingExecutorPool &operator=(const BookingExecutorPool &) = delete;

  bool submitAuth(const repository::AuthRequest &request, QObject *receiver,
                  BookingCallback callback);
  bool submit(const repository::BookingRequest &request, QObject *receiver,
              BookingCallback callback);
  bool submitReschedule(quint64 orderId, const repository::BookingRequest &request,
                        QObject *receiver, BookingCallback callback);
  bool submitCancel(const repository::OrderMutation &request, QObject *receiver,
                    BookingCallback callback);
  bool submitMutation(const repository::OrderMutation &request, QObject *receiver,
                      BookingCallback callback);
  bool submitSnapshot(const QString &sessionToken, QObject *receiver,
                      BookingCallback callback);
  bool submitInventory(const QString &date, QObject *receiver,
                       BookingCallback callback);
  bool submitOrder(quint64 userId, quint64 orderId, QObject *receiver,
                   BookingCallback callback);
  bool submitEvents(quint64 userId, quint64 afterId, QObject *receiver,
                    BookingCallback callback);
  bool submitMarkPublished(quint64 eventId, QObject *receiver,
                           BookingCallback callback);
  bool submitNotifications(quint64 userId, quint64 beforeId, QObject *receiver,
                           BookingCallback callback);
  int workerCount() const;

private:
  class Worker;
  std::vector<std::unique_ptr<Worker>> workers_;
  std::atomic<quint64> next_ = 0;
};
} // namespace application
