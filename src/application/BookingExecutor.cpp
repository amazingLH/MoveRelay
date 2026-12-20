#include "application/BookingExecutor.h"
#ifdef MOVERELAY_WITH_REDIS
#include "application/InventoryCache.h"
#endif
#include <QMutex>
#include <QQueue>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>
#include <algorithm>

namespace application {
namespace {
struct Ticket {
  enum class Kind { auth, book, reschedule, cancel, mutate, snapshot, inventory,
                    order, events, markPublished, notifications } kind;
  repository::BookingRequest booking;
  repository::OrderMutation mutation;
  QString credential;
  QPointer<QObject> receiver;
  BookingCallback callback;
  repository::AuthRequest auth;
  repository::EventRequest event;
};
} // namespace

class BookingExecutorPool::Worker final : public QThread {
public:
  Worker(infrastructure::MySqlConfig config, int capacity)
      : config_(std::move(config)), capacity_(capacity) {}

  ~Worker() override {
    stop();
    wait();
  }

  bool submit(Ticket &&ticket) {
    QMutexLocker locker(&mutex_);
    if (stopping_ || queue_.size() >= capacity_)
      return false;
    queue_.enqueue(std::move(ticket));
    ready_.wakeOne();
    return true;
  }

  void stop() {
    QMutexLocker locker(&mutex_);
    stopping_ = true;
    ready_.wakeAll();
  }

protected:
  void run() override {
    repository::MySqlBookingRepository repository(config_);
#ifdef MOVERELAY_WITH_REDIS
    infrastructure::RedisClient redis(infrastructure::RedisConfig::fromEnvironment());
    InventoryCache cache(redis, repository);
#endif
    while (true) {
      Ticket ticket;
      {
        QMutexLocker locker(&mutex_);
        while (!stopping_ && queue_.isEmpty())
          ready_.wait(&mutex_);
        if (stopping_)
          return;
        ticket = queue_.dequeue();
      }
      if (!repository.open()) {
        const repository::BookingResult result{false, 503, repository.lastError(), {}};
        if (ticket.receiver)
          QTimer::singleShot(0, ticket.receiver,
                             [callback = std::move(ticket.callback), result] {
                               callback(result);
                             });
        continue;
      }
      repository::BookingResult result;
      if (ticket.kind == Ticket::Kind::auth)
        result = repository.authenticate(ticket.auth);
      else if (ticket.kind == Ticket::Kind::book)
        result = repository.book(ticket.booking);
      else if (ticket.kind == Ticket::Kind::reschedule)
        result = repository.reschedule(ticket.mutation.orderId, ticket.booking);
      else if (ticket.kind == Ticket::Kind::cancel)
        result = repository.cancel(ticket.mutation);
      else if (ticket.kind == Ticket::Kind::mutate)
        result = repository.mutate(ticket.mutation);
      else if (ticket.kind == Ticket::Kind::snapshot)
        result = repository.sessionSnapshot(ticket.credential);
      else if (ticket.kind == Ticket::Kind::inventory) {
#ifdef MOVERELAY_WITH_REDIS
        result = cache.fetch(ticket.credential);
#else
        result = repository.inventory(ticket.credential);
#endif
      } else if (ticket.kind == Ticket::Kind::order)
        result = repository.order(ticket.mutation.userId, ticket.mutation.orderId);
      else if (ticket.kind == Ticket::Kind::events)
        result = repository.events(ticket.event);
      else if (ticket.kind == Ticket::Kind::markPublished)
        result = repository.markPublished(ticket.event.afterId);
      else
        result = repository.notifications(ticket.event.userId, ticket.event.afterId,
                                          ticket.event.limit);
#ifdef MOVERELAY_WITH_REDIS
      if (result.ok && (ticket.kind == Ticket::Kind::book ||
                        ticket.kind == Ticket::Kind::reschedule ||
                        ticket.kind == Ticket::Kind::cancel ||
                        ticket.kind == Ticket::Kind::mutate)) {
        cache.invalidate(result.response["date"].toString());
        const auto previousDate = result.response["previousDate"].toString();
        if (!previousDate.isEmpty() && previousDate != result.response["date"].toString())
          cache.invalidate(previousDate);
      }
#endif
      if (ticket.receiver)
        QTimer::singleShot(0, ticket.receiver,
                           [callback = std::move(ticket.callback), result] {
                             callback(result);
                           });
    }
  }

private:
  infrastructure::MySqlConfig config_;
  int capacity_;
  QMutex mutex_;
  QWaitCondition ready_;
  QQueue<Ticket> queue_;
  bool stopping_ = false;
};

BookingExecutorPool::BookingExecutorPool(infrastructure::MySqlConfig config,
                                         int workerCount, int queueCapacity) {
  const int workers = std::clamp(workerCount, 1, 8);
  const int capacity = std::clamp(queueCapacity, 1, 256);
  workers_.reserve(workers);
  for (int i = 0; i < workers; ++i) {
    workers_.push_back(std::make_unique<Worker>(config, capacity));
    workers_.back()->start();
  }
}

BookingExecutorPool::~BookingExecutorPool() {
  for (auto &worker : workers_)
    worker->stop();
  for (auto &worker : workers_)
    worker->wait();
}

bool BookingExecutorPool::submitAuth(const repository::AuthRequest &request,
                                     QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  Ticket ticket{Ticket::Kind::auth, {}, {}, {}, receiver, std::move(callback), request};
  return workers_[static_cast<int>(index)]->submit(std::move(ticket));
}

bool BookingExecutorPool::submit(const repository::BookingRequest &request,
                                 QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::book, request, {}, {}, receiver, std::move(callback)});
}

bool BookingExecutorPool::submitReschedule(
    quint64 orderId, const repository::BookingRequest &request, QObject *receiver,
    BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  repository::OrderMutation mutation;
  mutation.orderId = orderId;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::reschedule, request, mutation, {}, receiver,
             std::move(callback)});
}

bool BookingExecutorPool::submitCancel(const repository::OrderMutation &request,
                                       QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::cancel, {}, request, {}, receiver, std::move(callback)});
}

bool BookingExecutorPool::submitMutation(const repository::OrderMutation &request,
                                         QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::mutate, {}, request, {}, receiver, std::move(callback)});
}

bool BookingExecutorPool::submitSnapshot(const QString &sessionToken,
                                         QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::snapshot, {}, {}, sessionToken, receiver, std::move(callback)});
}

bool BookingExecutorPool::submitInventory(const QString &date, QObject *receiver,
                                          BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::inventory, {}, {}, date, receiver, std::move(callback)});
}

bool BookingExecutorPool::submitOrder(quint64 userId, quint64 orderId,
                                      QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  repository::OrderMutation mutation;
  mutation.userId = userId;
  mutation.orderId = orderId;
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::order, {}, mutation, {}, receiver, std::move(callback), {}, {}});
}

bool BookingExecutorPool::submitEvents(quint64 userId, quint64 afterId,
                                       QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  repository::EventRequest event{userId, afterId, 100};
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::events, {}, {}, {}, receiver, std::move(callback), {}, event});
}

bool BookingExecutorPool::submitMarkPublished(quint64 eventId, QObject *receiver,
                                              BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  repository::EventRequest event{0, eventId, 1};
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::markPublished, {}, {}, {}, receiver, std::move(callback), {}, event});
}

bool BookingExecutorPool::submitNotifications(quint64 userId, quint64 beforeId,
                                              QObject *receiver, BookingCallback callback) {
  if (!receiver || workers_.empty())
    return false;
  repository::EventRequest event{userId, beforeId, 50};
  const auto index = next_.fetch_add(1) % static_cast<quint64>(workers_.size());
  return workers_[static_cast<int>(index)]->submit(
      Ticket{Ticket::Kind::notifications, {}, {}, {}, receiver, std::move(callback), {}, event});
}

int BookingExecutorPool::workerCount() const {
  return static_cast<int>(workers_.size());
}
} // namespace application
