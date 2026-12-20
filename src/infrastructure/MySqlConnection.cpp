#include "infrastructure/MySqlConnection.h"
#include <mysql.h>
#include <mutex>
#include <vector>

namespace infrastructure {
namespace {
struct StatementGuard {
  MYSQL_STMT *value = nullptr;
  ~StatementGuard() {
    if (value)
      mysql_stmt_close(value);
  }
};
struct ResultGuard {
  MYSQL_RES *value = nullptr;
  ~ResultGuard() {
    if (value)
      mysql_free_result(value);
  }
};
struct Parameter {
  QByteArray bytes;
  qlonglong integer = 0;
  double real = 0;
  unsigned long length = 0;
  bool isNull = false;
  MYSQL_BIND bind{};
};
struct Column {
  QByteArray buffer;
  unsigned long length = 0;
  bool isNull = false;
  bool truncated = false;
  MYSQL_BIND bind{};
};
MySqlResult statementError(MYSQL_STMT *statement) {
  return {false,
          mysql_stmt_errno(statement),
          QString::fromUtf8(mysql_stmt_error(statement)),
          {},
          0,
          0};
}
MySqlResult connectionError(const QString &message, unsigned int code = 0) {
  return {false, code, message, {}, 0, 0};
}
} // namespace

MySqlConfig MySqlConfig::fromEnvironment() {
  MySqlConfig config;
  auto value = [](const char *name, const QString &fallback) {
    const auto current = qEnvironmentVariable(name);
    return current.isEmpty() ? fallback : current;
  };
  config.host = value("MOVERELAY_DB_HOST", config.host);
  config.port = value("MOVERELAY_DB_PORT", QString::number(config.port)).toUShort();
  config.database = value("MOVERELAY_DB_NAME", config.database);
  config.user = value("MOVERELAY_DB_USER", config.user);
  config.password = qEnvironmentVariable("MOVERELAY_DB_PASSWORD");
  return config;
}

MySqlConnection::MySqlConnection(MySqlConfig config) : config_(std::move(config)) {}
MySqlConnection::~MySqlConnection() {
  if (handle_)
    mysql_close(handle_);
}

bool MySqlConnection::open() {
  if (handle_)
    return true;
  static std::once_flag libraryFlag;
  static int libraryStatus = 0;
  std::call_once(libraryFlag, [] {
    libraryStatus = mysql_library_init(0, nullptr, nullptr);
  });
  if (libraryStatus != 0) {
    lastError_ = "mysql_library_init failed";
    return false;
  }
  handle_ = mysql_init(nullptr);
  if (!handle_) {
    lastError_ = "mysql_init failed";
    return false;
  }
  unsigned int timeout = 3;
  mysql_options(handle_, MYSQL_OPT_CONNECT_TIMEOUT, &timeout);
  mysql_options(handle_, MYSQL_OPT_READ_TIMEOUT, &timeout);
  mysql_options(handle_, MYSQL_OPT_WRITE_TIMEOUT, &timeout);
  mysql_options(handle_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
  const auto host = config_.host.toUtf8();
  const auto user = config_.user.toUtf8();
  const auto password = config_.password.toUtf8();
  const auto database = config_.database.toUtf8();
  if (!mysql_real_connect(handle_, host.constData(), user.constData(),
                          password.constData(), database.constData(), config_.port,
                          nullptr, 0)) {
    lastError_ = QString::fromUtf8(mysql_error(handle_));
    mysql_close(handle_);
    handle_ = nullptr;
    return false;
  }
  const char timezone[] = "SET time_zone = '+00:00'";
  if (mysql_real_query(handle_, timezone, sizeof(timezone) - 1)) {
    lastError_ = QString::fromUtf8(mysql_error(handle_));
    mysql_close(handle_);
    handle_ = nullptr;
    return false;
  }
  return true;
}

bool MySqlConnection::isOpen() const { return handle_ != nullptr; }
QString MySqlConnection::lastError() const { return lastError_; }

MySqlResult MySqlConnection::execute(const QString &sql,
                                     const QVariantList &parameters) {
  if (!handle_)
    return connectionError("MySQL connection is not open");
  StatementGuard statement{mysql_stmt_init(handle_)};
  if (!statement.value)
    return connectionError("mysql_stmt_init failed");
  const auto text = sql.toUtf8();
  if (mysql_stmt_prepare(statement.value, text.constData(),
                         static_cast<unsigned long>(text.size())))
    return statementError(statement.value);
  if (mysql_stmt_param_count(statement.value) != static_cast<unsigned int>(parameters.size()))
    return connectionError("SQL parameter count does not match placeholders");

  std::vector<Parameter> input(static_cast<size_t>(parameters.size()));
  std::vector<MYSQL_BIND> inputBinds(input.size());
  for (int i = 0; i < parameters.size(); ++i) {
    auto &target = input[static_cast<size_t>(i)];
    const auto &value = parameters[i];
    if (value.isNull()) {
      target.isNull = true;
      target.bind.buffer_type = MYSQL_TYPE_NULL;
    } else if (value.type() == QVariant::Bool || value.type() == QVariant::Int ||
               value.type() == QVariant::UInt || value.type() == QVariant::LongLong ||
               value.type() == QVariant::ULongLong) {
      target.integer = value.toLongLong();
      target.bind.buffer_type = MYSQL_TYPE_LONGLONG;
      target.bind.buffer = &target.integer;
    } else if (value.type() == QVariant::Double) {
      target.real = value.toDouble();
      target.bind.buffer_type = MYSQL_TYPE_DOUBLE;
      target.bind.buffer = &target.real;
    } else {
      target.bytes = value.type() == QVariant::ByteArray ? value.toByteArray()
                                                         : value.toString().toUtf8();
      target.length = static_cast<unsigned long>(target.bytes.size());
      target.bind.buffer_type = MYSQL_TYPE_STRING;
      target.bind.buffer = const_cast<char *>(target.bytes.constData());
      target.bind.buffer_length = target.length;
      target.bind.length = &target.length;
    }
    inputBinds[static_cast<size_t>(i)] = target.bind;
  }
  if (!inputBinds.empty() && mysql_stmt_bind_param(statement.value, inputBinds.data()))
    return statementError(statement.value);
  if (mysql_stmt_execute(statement.value))
    return statementError(statement.value);

  MySqlResult result;
  result.ok = true;
  result.affectedRows = mysql_stmt_affected_rows(statement.value);
  result.insertId = mysql_stmt_insert_id(statement.value);
  ResultGuard metadata{mysql_stmt_result_metadata(statement.value)};
  if (!metadata.value)
    return result;

  bool updateMaxLength = true;
  mysql_stmt_attr_set(statement.value, STMT_ATTR_UPDATE_MAX_LENGTH, &updateMaxLength);
  if (mysql_stmt_store_result(statement.value))
    return statementError(statement.value);
  const auto count = mysql_num_fields(metadata.value);
  const auto fields = mysql_fetch_fields(metadata.value);
  std::vector<Column> output(count);
  std::vector<MYSQL_BIND> outputBinds(count);
  for (unsigned int i = 0; i < count; ++i) {
    if (fields[i].max_length > 16 * 1024 * 1024)
      return connectionError("MySQL result field exceeds 16 MiB safety limit");
    auto &column = output[i];
    const auto capacity = static_cast<int>(fields[i].max_length) + 1;
    column.buffer = QByteArray(capacity, '\0');
    column.bind.buffer_type = MYSQL_TYPE_STRING;
    column.bind.buffer = column.buffer.data();
    column.bind.buffer_length = static_cast<unsigned long>(column.buffer.size());
    column.bind.length = &column.length;
    column.bind.is_null = &column.isNull;
    column.bind.error = &column.truncated;
    outputBinds[i] = column.bind;
  }
  if (count && mysql_stmt_bind_result(statement.value, outputBinds.data()))
    return statementError(statement.value);
  while (true) {
    const int status = mysql_stmt_fetch(statement.value);
    if (status == MYSQL_NO_DATA)
      break;
    if (status != 0 && status != MYSQL_DATA_TRUNCATED)
      return statementError(statement.value);
    QVariantList row;
    for (unsigned int i = 0; i < count; ++i) {
      const auto &column = output[i];
      if (column.truncated)
        return connectionError("MySQL result field was truncated");
      row << (column.isNull ? QVariant()
                            : QVariant(QString::fromUtf8(column.buffer.constData(),
                                                        static_cast<int>(column.length))));
    }
    result.rows << row;
  }
  mysql_stmt_free_result(statement.value);
  return result;
}

MySqlResult MySqlConnection::transactionCommand(const QString &sql) {
  if (!handle_)
    return connectionError("MySQL connection is not open");
  const auto text = sql.toUtf8();
  if (mysql_real_query(handle_, text.constData(),
                       static_cast<unsigned long>(text.size())))
    return connectionError(QString::fromUtf8(mysql_error(handle_)), mysql_errno(handle_));
  MySqlResult result;
  result.ok = true;
  return result;
}

MySqlTransaction::MySqlTransaction(MySqlConnection &connection) : connection_(connection) {}
MySqlTransaction::~MySqlTransaction() {
  if (active_)
    rollback();
}
bool MySqlTransaction::begin() {
  const auto result = connection_.transactionCommand("START TRANSACTION");
  active_ = result.ok;
  lastError_ = result.error;
  return active_;
}
bool MySqlTransaction::commit() {
  if (!active_)
    return false;
  const auto result = connection_.transactionCommand("COMMIT");
  lastError_ = result.error;
  if (result.ok)
    active_ = false;
  return result.ok;
}
void MySqlTransaction::rollback() {
  if (!active_)
    return;
  connection_.transactionCommand("ROLLBACK");
  active_ = false;
}
bool MySqlTransaction::active() const { return active_; }
QString MySqlTransaction::lastError() const { return lastError_; }
} // namespace infrastructure
