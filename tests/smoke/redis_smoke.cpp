#include "infrastructure/RedisClient.h"
#include <QtCore>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  using namespace infrastructure;
  RedisClient client(RedisConfig::fromEnvironment());
  if (!client.open()) {
    QTextStream(stderr) << "Redis connection failed: " << client.lastError() << "\n";
    return 2;
  }
  const auto key = QByteArray("mr:v1:health:") + QUuid::createUuid().toByteArray();
  const auto lockKey = key + ":lock";
  bool valid = client.setPx(key, "ready", 5000).value == "OK";
  const auto read = client.get(key);
  valid = read.ok && !read.nil && read.value == "ready" && valid;
  valid = client.del(key).integer == 1 && valid;
  valid = client.setNxPx(lockKey, "owner-a", 5000).value == "OK" && valid;
  const auto contended = client.setNxPx(lockKey, "owner-b", 5000);
  valid = contended.ok && contended.nil && valid;
  const QByteArray script =
      "if redis.call('get',KEYS[1]) == ARGV[1] then "
      "return redis.call('del',KEYS[1]) else return 0 end";
  valid = client.execute({"EVAL", script, "1", lockKey, "owner-b"}).integer == 0 && valid;
  valid = client.execute({"EVAL", script, "1", lockKey, "owner-a"}).integer == 1 && valid;
  QTextStream(stdout) << "Redis AUTH/PING/SET/GET/DEL and owner-checked lock release: "
                      << (valid ? "OK" : "FAILED") << "\n";
  return valid ? 0 : 3;
}
