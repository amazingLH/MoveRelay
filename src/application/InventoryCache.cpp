#include "application/InventoryCache.h"
#include <QRandomGenerator>
#include <QThread>

namespace application {
QMutex InventoryCache::flightsMutex_;
QHash<QString, QSharedPointer<QWaitCondition>> InventoryCache::flights_;

namespace {
QByteArray cacheKey(const QString &campus, const QString &date) {
  return QString("mr:pg:v1:slots:%1:%2").arg(campus, date).toUtf8();
}
QByteArray generationKey(const QString &campus, const QString &date) {
  return QString("mr:pg:v1:gen:slots:%1:%2").arg(campus, date).toUtf8();
}
QByteArray lockKey(const QString &campus, const QString &date) {
  return QString("mr:pg:v1:lock:slots:%1:%2").arg(campus, date).toUtf8();
}
QByteArray compact(const O &value) {
  return QJsonDocument(value).toJson(QJsonDocument::Compact);
}
const QByteArray unlockScript =
    "if redis.call('get',KEYS[1]) == ARGV[1] then "
    "return redis.call('del',KEYS[1]) else return 0 end";
const QByteArray storeScript =
    "if (redis.call('get',KEYS[2]) or '0') ~= ARGV[3] then return 0 end "
    "local current=redis.call('get',KEYS[1]) "
    "if current then local ok,data=pcall(cjson.decode,current) "
    "if ok and tonumber(data.revision or '0') > tonumber(ARGV[2]) then return 0 end end "
    "redis.call('set',KEYS[1],ARGV[1],'PX',ARGV[4]) return 1";
const QByteArray invalidateScript =
    "redis.call('incr',KEYS[2]) return redis.call('del',KEYS[1])";
} // namespace

InventoryCache::InventoryCache(infrastructure::RedisClient &redis,
                               repository::BookingRepository &repository)
    : redis_(redis), repository_(repository) {}

bool InventoryCache::redisReady() {
  if (circuitUntil_.isValid() && QDateTime::currentDateTime() < circuitUntil_) {
    ++metrics_.circuitSkips;
    return false;
  }
  if (redis_.isOpen() || redis_.open())
    return true;
  redisFailure(redis_.lastError());
  return false;
}

void InventoryCache::redisFailure(const QString &) {
  ++metrics_.errors;
  circuitUntil_ = QDateTime::currentDateTime().addSecs(1);
}

std::optional<O> InventoryCache::readCache(const QString &date, const QString &campus) {
  if (!redisReady())
    return std::nullopt;
  const auto result = redis_.get(cacheKey(campus, date));
  if (!result.ok) {
    redisFailure(result.error);
    return std::nullopt;
  }
  if (result.nil)
    return std::nullopt;
  QJsonParseError error{};
  const auto document = QJsonDocument::fromJson(result.value, &error);
  if (error.error != QJsonParseError::NoError || !document.isObject()) {
    redisFailure("Invalid inventory JSON in Redis");
    return std::nullopt;
  }
  ++metrics_.hits;
  auto cached=document.object();
  cached["inventorySource"]="Redis";
  return cached;
}

repository::BookingResult InventoryCache::fetch(const QString &date,
                                                const QString &campus) {
  const auto parsed = QDate::fromString(date, Qt::ISODate);
  if (!parsed.isValid() || parsed.toString(Qt::ISODate) != date ||
      parsed < QDate::currentDate() || parsed > QDate::currentDate().addDays(7))
    return {false, 400, "日期超出可预约范围", {}};
  const QString pendingKey = campus + "\n" + date;
  if (pendingInvalidations_.contains(pendingKey)) {
    ++metrics_.retries;
    if (invalidate(date, campus))
      pendingInvalidations_.remove(pendingKey);
    else {
      ++metrics_.databaseLoads;
      return repository_.inventory(date);
    }
  }
  if (auto cached = readCache(date, campus))
    return {true, 200, {}, *cached};
  ++metrics_.misses;

  QSharedPointer<QWaitCondition> wait;
  bool leader = false;
  {
    QMutexLocker locker(&flightsMutex_);
    const auto found = flights_.find(pendingKey);
    if (found != flights_.end())
      wait = found.value();
    else {
      wait = QSharedPointer<QWaitCondition>::create();
      flights_.insert(pendingKey, wait);
      leader = true;
    }
  }
  if (!leader) {
    ++metrics_.lockWaits;
    {
      QMutexLocker locker(&flightsMutex_);
      wait->wait(&flightsMutex_, 500);
    }
    if (auto cached = readCache(date, campus))
      return {true, 200, {}, *cached};
  }
  auto result = load(date, campus);
  if (leader) {
    QMutexLocker locker(&flightsMutex_);
    flights_.remove(pendingKey);
    wait->wakeAll();
  }
  return result;
}

repository::BookingResult InventoryCache::load(const QString &date,
                                               const QString &campus) {
  bool locked = false;
  const auto owner = QUuid::createUuid().toByteArray(QUuid::WithoutBraces);
  const auto distributedKey = lockKey(campus, date);
  if (redisReady()) {
    const auto acquired = redis_.setNxPx(distributedKey, owner, 3000);
    if (!acquired.ok)
      redisFailure(acquired.error);
    else if (acquired.value == "OK")
      locked = true;
    else {
      ++metrics_.lockWaits;
      for (int attempt = 0; attempt < 5; ++attempt) {
        ++metrics_.retries;
        QThread::msleep(40);
        if (auto cached = readCache(date, campus)) {
          if (locked)
            redis_.execute({"EVAL", unlockScript, "1", distributedKey, owner});
          return {true, 200, {}, *cached};
        }
      }
    }
  }
  if (locked) {
    if (auto cached = readCache(date, campus)) {
      redis_.execute({"EVAL", unlockScript, "1", distributedKey, owner});
      return {true, 200, {}, *cached};
    }
  }

  QByteArray generation = "0";
  bool allowStore = redisReady();
  if (allowStore) {
    const auto current = redis_.get(generationKey(campus, date));
    if (!current.ok) {
      redisFailure(current.error);
      allowStore = false;
    } else if (!current.nil)
      generation = current.value;
  }
  ++metrics_.databaseLoads;
  auto result = repository_.inventory(date);
  if (result.ok && allowStore && redisReady()) {
    const int ttl = result.response["carts"].toArray().isEmpty()
                        ? 2000
                        : QRandomGenerator::global()->bounded(15000, 30001);
    const auto stored = redis_.execute(
        {"EVAL", storeScript, "2", cacheKey(campus, date), generationKey(campus, date),
         compact(result.response), result.response["revision"].toString().toUtf8(),
         generation, QByteArray::number(ttl)});
    if (!stored.ok)
      redisFailure(stored.error);
    else if (stored.integer == 0)
      ++metrics_.stalePrevented;
  }
  if (locked) {
    const auto released = redis_.execute({"EVAL", unlockScript, "1", distributedKey, owner});
    if (!released.ok)
      redisFailure(released.error);
  }
  return result;
}

bool InventoryCache::invalidate(const QString &date, const QString &campus) {
  const QString pendingKey = campus + "\n" + date;
  if (!redisReady()) {
    pendingInvalidations_.insert(pendingKey);
    return false;
  }
  const auto result = redis_.execute(
      {"EVAL", invalidateScript, "2", cacheKey(campus, date), generationKey(campus, date)});
  if (!result.ok) {
    redisFailure(result.error);
    pendingInvalidations_.insert(pendingKey);
    return false;
  }
  ++metrics_.invalidations;
  pendingInvalidations_.remove(pendingKey);
  return true;
}

CacheMetrics InventoryCache::metrics() const { return metrics_; }
} // namespace application
