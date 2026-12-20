#pragma once
#include <QtCore>

struct redisContext;

namespace infrastructure {
struct RedisConfig {
  QString host = "127.0.0.1";
  quint16 port = 6379;
  QString password;
  int timeoutMs = 500;
  static RedisConfig fromEnvironment();
};

struct RedisResult {
  bool ok = false;
  bool nil = false;
  int type = 0;
  qlonglong integer = 0;
  QByteArray value;
  QVector<RedisResult> elements;
  QString error;
};

class RedisClient {
public:
  explicit RedisClient(RedisConfig config);
  ~RedisClient();
  RedisClient(const RedisClient &) = delete;
  RedisClient &operator=(const RedisClient &) = delete;

  bool open();
  bool isOpen() const;
  QString lastError() const;
  RedisResult execute(const QVector<QByteArray> &arguments);
  RedisResult get(const QByteArray &key);
  RedisResult setPx(const QByteArray &key, const QByteArray &value, int ttlMs);
  RedisResult setNxPx(const QByteArray &key, const QByteArray &value, int ttlMs);
  RedisResult del(const QByteArray &key);

private:
  RedisConfig config_;
  redisContext *context_ = nullptr;
  QString lastError_;
};
} // namespace infrastructure
