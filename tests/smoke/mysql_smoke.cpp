#include "infrastructure/MySqlConnection.h"
#include <QtCore>

int main(int argc, char **argv) {
  QCoreApplication app(argc, argv);
  using namespace infrastructure;
  const auto config = MySqlConfig::fromEnvironment();
  if (config.password.isEmpty() &&
      !qEnvironmentVariableIsSet("MOVERELAY_DB_ALLOW_EMPTY_PASSWORD")) {
    qCritical().noquote() << "MOVERELAY_DB_PASSWORD is not configured";
    return 2;
  }
  MySqlConnection connection(config);
  if (!connection.open()) {
    qCritical().noquote() << "MySQL connection failed:" << connection.lastError();
    return 3;
  }
  const auto result = connection.execute(
      "SELECT VERSION(), DATABASE(), "
      "(SELECT COUNT(*) FROM information_schema.tables WHERE table_schema = DATABASE())");
  if (!result.ok || result.rows.size() != 1 || result.rows.first().size() != 3) {
    qCritical().noquote() << "MySQL smoke query failed:" << result.errorCode
                          << result.error;
    return 4;
  }
  MySqlTransaction transaction(connection);
  if (!transaction.begin()) {
    QTextStream(stderr) << "MySQL transaction could not start: "
                        << transaction.lastError() << "\n";
    return 5;
  }
  const auto lock = connection.execute("SELECT id FROM carts ORDER BY id LIMIT 1 FOR UPDATE");
  if (!lock.ok) {
    qCritical().noquote() << "MySQL row-lock query failed:" << lock.error;
    return 6;
  }
  transaction.rollback();
  const auto values = result.rows.first();
  QTextStream(stdout) << "MySQL " << values[0].toString() << ", database="
                      << values[1].toString() << ", tables=" << values[2].toString()
                      << ", transaction/row lock/rollback OK\n";
  return 0;
}
