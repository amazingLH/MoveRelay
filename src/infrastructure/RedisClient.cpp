#include "infrastructure/RedisClient.h"
#ifdef _WIN32
#include <winsock2.h>
#endif
#include <hiredis.h>
#include <memory>
#include <vector>

namespace infrastructure {
namespace {
using Reply = std::unique_ptr<redisReply, decltype(&freeReplyObject)>;
RedisResult convert(redisReply *reply) {
  RedisResult result;
  if (!reply)
    return result;
  result.ok = reply->type != REDIS_REPLY_ERROR;
  result.type = reply->type;
  result.nil = reply->type == REDIS_REPLY_NIL;
  result.integer = static_cast<qlonglong>(reply->integer);
  if (reply->type == REDIS_REPLY_ERROR)
    result.error = QString::fromUtf8(reply->str, static_cast<int>(reply->len));
  else if (reply->str)
    result.value = QByteArray(reply->str, static_cast<int>(reply->len));
  if (reply->type == REDIS_REPLY_ARRAY)
    for (size_t i = 0; i < reply->elements; ++i)
      result.elements << convert(reply->element[i]);
  return result;
}
RedisResult failure(const QString &message) {
  RedisResult result;
  result.error = message;
  return result;
}
} // namespace

RedisConfig RedisConfig::fromEnvironment() {
  RedisConfig config;
  config.host = qEnvironmentVariable("MOVERELAY_REDIS_HOST", config.host);
  config.port =
      qEnvironmentVariable("MOVERELAY_REDIS_PORT", QString::number(config.port))
          .toUShort();
  config.password = qEnvironmentVariable("MOVERELAY_REDIS_PASSWORD");
  const auto timeout =
      qEnvironmentVariableIntValue("MOVERELAY_REDIS_TIMEOUT_MS");
  if (timeout > 0)
    config.timeoutMs = timeout;
  return config;
}

RedisClient::RedisClient(RedisConfig config) : config_(std::move(config)) {}
RedisClient::~RedisClient() {
  if (context_)
    redisFree(context_);
}

bool RedisClient::open() {
  if (isOpen())
    return true;
  if (context_) {
    redisFree(context_);
    context_ = nullptr;
  }
  const auto host = config_.host.toUtf8();
  timeval timeout{config_.timeoutMs / 1000, (config_.timeoutMs % 1000) * 1000};
  context_ = redisConnectWithTimeout(host.constData(), config_.port, timeout);
  if (!context_) {
    lastError_ = "redisConnectWithTimeout returned null";
    return false;
  }
  if (context_->err) {
    lastError_ = QString::fromUtf8(context_->errstr);
    redisFree(context_);
    context_ = nullptr;
    return false;
  }
  if (config_.timeoutMs > 0 && redisSetTimeout(context_, timeout) != REDIS_OK) {
    lastError_ = QString::fromUtf8(context_->errstr);
    redisFree(context_);
    context_ = nullptr;
    return false;
  }
  if (!config_.password.isEmpty()) {
    const auto password = config_.password.toUtf8();
    const auto auth = execute({"AUTH", password});
    if (!auth.ok) {
      lastError_ = auth.error;
      redisFree(context_);
      context_ = nullptr;
      return false;
    }
  }
  const auto ping = execute({"PING"});
  if (!ping.ok || ping.value != "PONG") {
    lastError_ =
        ping.error.isEmpty() ? QString("Unexpected PING response") : ping.error;
    redisFree(context_);
    context_ = nullptr;
    return false;
  }
  return true;
}

bool RedisClient::isOpen() const { return context_ && !context_->err; }
QString RedisClient::lastError() const { return lastError_; }

RedisResult RedisClient::execute(const QVector<QByteArray> &arguments) {
  if (!context_)
    return failure("Redis connection is not open");
  if (arguments.isEmpty())
    return failure("Redis command is empty");
  std::vector<const char *> argv;
  std::vector<size_t> lengths;
  argv.reserve(arguments.size());
  lengths.reserve(arguments.size());
  for (const auto &argument : arguments) {
    argv.push_back(argument.constData());
    lengths.push_back(static_cast<size_t>(argument.size()));
  }
  Reply reply(static_cast<redisReply *>(
                  redisCommandArgv(context_, static_cast<int>(argv.size()),
                                   argv.data(), lengths.data())),
              &freeReplyObject);
  if (!reply) {
    lastError_ = QString::fromUtf8(context_->errstr);
    return failure(lastError_);
  }
  return convert(reply.get());
}

RedisResult RedisClient::get(const QByteArray &key) {
  return execute({"GET", key});
}
RedisResult RedisClient::setPx(const QByteArray &key, const QByteArray &value,
                               int ttlMs) {
  return execute({"SET", key, value, "PX", QByteArray::number(ttlMs)});
}
RedisResult RedisClient::setNxPx(const QByteArray &key, const QByteArray &value,
                                 int ttlMs) {
  return execute({"SET", key, value, "NX", "PX", QByteArray::number(ttlMs)});
}
RedisResult RedisClient::del(const QByteArray &key) {
  return execute({"DEL", key});
}
} // namespace infrastructure
