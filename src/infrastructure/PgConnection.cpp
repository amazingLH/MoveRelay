#include "infrastructure/PgConnection.h"
#include <memory>

namespace infrastructure {
namespace {
// Windows packages ship libpq beside the server. Resolve its stable C ABI
// once, without depending on a system-wide PostgreSQL installation.
struct PgResultSet;
struct Client {
  QLibrary lib;
  PgHandle *(*connectDb)(const char *const *, const char *const *,
                         int) = nullptr;
  void (*finish)(PgHandle *) = nullptr;
  int (*status)(const PgHandle *) = nullptr;
  PgResultSet *(*exec)(PgHandle *, const char *, int, const unsigned *,
                       const char *const *, const int *, const int *,
                       int) = nullptr;
  int (*resultStatus)(const PgResultSet *) = nullptr;
  char *(*field)(const PgResultSet *, int) = nullptr;
  char *(*tuples)(PgResultSet *) = nullptr;
  int (*rows)(const PgResultSet *) = nullptr;
  int (*cols)(const PgResultSet *) = nullptr;
  int (*isNull)(const PgResultSet *, int, int) = nullptr;
  char *(*value)(const PgResultSet *, int, int) = nullptr;
  void (*clear)(PgResultSet *) = nullptr;
  bool ready = false;
  Client() {
#ifdef Q_OS_WIN
    lib.setFileName(QCoreApplication::applicationDirPath() + "/libpq.dll");
#else
    lib.setFileName("libpq");
#endif
    if (!lib.load())
      return;
#define LOAD(name, symbol)                                                     \
  name = reinterpret_cast<decltype(name)>(lib.resolve(symbol));                \
  if (!name)                                                                   \
  return
    LOAD(connectDb, "PQconnectdbParams");
    LOAD(finish, "PQfinish");
    LOAD(status, "PQstatus");
    LOAD(exec, "PQexecParams");
    LOAD(resultStatus, "PQresultStatus");
    LOAD(field, "PQresultErrorField");
    LOAD(tuples, "PQcmdTuples");
    LOAD(rows, "PQntuples");
    LOAD(cols, "PQnfields");
    LOAD(isNull, "PQgetisnull");
    LOAD(value, "PQgetvalue");
    LOAD(clear, "PQclear");
#undef LOAD
    ready = true;
  }
};
Client &pg() {
  static Client client;
  return client;
}
} // namespace

PgConfig PgConfig::fromEnvironment() {
  PgConfig config;
  auto value = [](const char *name, const QString &fallback) {
    const auto current = qEnvironmentVariable(name);
    return current.isEmpty() ? fallback : current;
  };
  config.host = value("MOVERELAY_DB_HOST", config.host);
  config.port =
      value("MOVERELAY_DB_PORT", QString::number(config.port)).toUShort();
  config.database = value("MOVERELAY_DB_NAME", config.database);
  config.user = value("MOVERELAY_DB_USER", config.user);
  config.password = qEnvironmentVariable("MOVERELAY_DB_PASSWORD");
  return config;
}

PgConnection::PgConnection(PgConfig config) : config_(std::move(config)) {}
PgConnection::~PgConnection() {
  if (handle_)
    pg().finish(handle_);
}
bool PgConnection::isOpen() const {
  return handle_ && pg().status(handle_) == 0;
}
QString PgConnection::lastError() const { return lastError_; }
bool PgConnection::open() {
  if (isOpen())
    return true;
  if (!pg().ready) {
    lastError_ = "libpq unavailable";
    return false;
  }
  if (handle_)
    pg().finish(handle_);
  auto host = config_.host.toUtf8(), port = QByteArray::number(config_.port),
       db = config_.database.toUtf8(), user = config_.user.toUtf8(),
       password = config_.password.toUtf8();
  const char *keys[] = {"host",
                        "port",
                        "dbname",
                        "user",
                        "password",
                        "connect_timeout",
                        "client_encoding",
                        "options",
                        nullptr};
  const char *values[] = {host.constData(),
                          port.constData(),
                          db.constData(),
                          user.constData(),
                          password.constData(),
                          "5",
                          "UTF8",
                          "-c TimeZone=UTC -c lock_timeout=5000 -c "
                          "statement_timeout=7000 -c idle_in_transaction_session_timeout=15000 -c DateStyle=ISO",
                          nullptr};
  handle_ = pg().connectDb(keys, values, 0);
  password.fill(0);
  lastError_ = isOpen() ? QString() : QString("PostgreSQL connection failed");
  return isOpen();
}
PgResult PgConnection::execute(const QString &sql, const QVariantList &params) {
  PgResult result;
  if (!isOpen()) {
    result.error = "PostgreSQL disconnected";
    return result;
  }
  QVector<QByteArray> data;
  QVector<const char *> values;
  data.reserve(params.size());
  for (const QVariant &p : params) {
    if (!p.isValid()) {
      values.append(nullptr);
      continue;
    }
    data.append(p.type() == QVariant::Bool ? QByteArray::number(int(p.toBool()))
                                           : p.toByteArray());
    if (data.last().contains('\0')) {
      result.error = "Invalid text parameter";
      return result;
    }
    values.append(data.last().constData());
  }
  // Repository SQL uses positional markers only, never interpolated values.
  QString query;
  int index = 0;
  for (auto ch : sql) {
    if (ch == '?')
      query += '$' + QString::number(++index);
    else
      query += ch;
  }
  if (index != params.size()) {
    result.error = "Parameter count mismatch";
    return result;
  }
  auto &api = pg();
  std::unique_ptr<PgResultSet, decltype(api.clear)> res(
      api.exec(handle_, query.toUtf8().constData(), params.size(), nullptr,
               values.constData(), nullptr, nullptr, 0),
      api.clear);
  auto *r = res.get();
  const int status = r ? api.resultStatus(r) : 0;
  if (status != 1 && status != 2) {
    const auto state = r ? QByteArray(api.field(r, 'C')) : QByteArray("08006");
    result.errorCode = state.toUInt();
    result.error = "SQLSTATE " + QString::fromLatin1(state);
    if (qEnvironmentVariableIsSet("MR_TEMP_DB") && r)
      qWarning().noquote() << sql << api.field(r, 'M');
    return result;
  }
  result.ok = true;
  result.affectedRows = QByteArray(api.tuples(r)).toULongLong();
  for (int i = 0; i < api.rows(r); ++i) {
    QVariantList row;
    for (int j = 0; j < api.cols(r); ++j)
      row.append(api.isNull(r, i, j)
                     ? QVariant()
                     : QVariant(QString::fromUtf8(api.value(r, i, j))));
    result.rows << row;
  }
  if (sql.endsWith("RETURNING id") && !result.rows.isEmpty())
    result.insertId = result.rows.first().first().toULongLong();
  return result;
}
PgResult PgConnection::transactionCommand(const QString &sql) {
  return execute(sql);
}
PgTransaction::PgTransaction(PgConnection &connection)
    : connection_(connection) {}
PgTransaction::~PgTransaction() {
  if (active_)
    rollback();
}
bool PgTransaction::begin() {
  const auto result = connection_.transactionCommand("START TRANSACTION");
  active_ = result.ok;
  lastError_ = result.error;
  return active_;
}
bool PgTransaction::commit() {
  if (!active_)
    return false;
  const auto result = connection_.transactionCommand("COMMIT");
  lastError_ = result.error;
  if (result.ok)
    active_ = false;
  return result.ok;
}
void PgTransaction::rollback() {
  if (!active_)
    return;
  connection_.transactionCommand("ROLLBACK");
  active_ = false;
}
bool PgTransaction::active() const { return active_; }
QString PgTransaction::lastError() const { return lastError_; }
} // namespace infrastructure
