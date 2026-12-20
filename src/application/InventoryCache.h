#pragma once
#include "../infrastructure/RedisClient.h"
#include "../repository/BookingRepository.h"
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QSharedPointer>
#include <QWaitCondition>
#include <optional>

namespace application {
struct CacheMetrics {
  quint64 hits = 0;
  quint64 misses = 0;
  quint64 databaseLoads = 0;
  quint64 lockWaits = 0;
  quint64 retries = 0;
  quint64 invalidations = 0;
  quint64 errors = 0;
  quint64 stalePrevented = 0;
  quint64 circuitSkips = 0;
};

class InventoryCache {
public:
  InventoryCache(infrastructure::RedisClient &redis,
                 repository::BookingRepository &repository);
  repository::BookingResult fetch(const QString &date, const QString &campus = "main");
  bool invalidate(const QString &date, const QString &campus = "main");
  CacheMetrics metrics() const;

private:
  repository::BookingResult load(const QString &date, const QString &campus);
  std::optional<O> readCache(const QString &date, const QString &campus);
  bool redisReady();
  void redisFailure(const QString &message);

  infrastructure::RedisClient &redis_;
  repository::BookingRepository &repository_;
  CacheMetrics metrics_;
  QDateTime circuitUntil_;
  QSet<QString> pendingInvalidations_;

  static QMutex flightsMutex_;
  static QHash<QString, QSharedPointer<QWaitCondition>> flights_;
};
} // namespace application
