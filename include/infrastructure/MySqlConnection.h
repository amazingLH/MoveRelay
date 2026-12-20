#pragma once
#include <QtCore>

struct MYSQL;

namespace infrastructure {
struct MySqlConfig {
  QString host = "127.0.0.1";
  quint16 port = 3306;
  QString database = "moverelay_dev";
  QString user = "moverelay_app";
  QString password;
  static MySqlConfig fromEnvironment();
};

struct MySqlResult {
  bool ok = false;
  unsigned int errorCode = 0;
  QString error;
  QVector<QVariantList> rows;
  quint64 affectedRows = 0;
  quint64 insertId = 0;
};

class MySqlConnection {
public:
  explicit MySqlConnection(MySqlConfig config);
  ~MySqlConnection();
  MySqlConnection(const MySqlConnection &) = delete;
  MySqlConnection &operator=(const MySqlConnection &) = delete;

  bool open();
  bool isOpen() const;
  QString lastError() const;
  MySqlResult execute(const QString &sql, const QVariantList &parameters = {});

private:
  MySqlResult transactionCommand(const QString &sql);
  friend class MySqlTransaction;

  MySqlConfig config_;
  MYSQL *handle_ = nullptr;
  QString lastError_;
};

class MySqlTransaction {
public:
  explicit MySqlTransaction(MySqlConnection &connection);
  ~MySqlTransaction();
  MySqlTransaction(const MySqlTransaction &) = delete;
  MySqlTransaction &operator=(const MySqlTransaction &) = delete;

  bool begin();
  bool commit();
  void rollback();
  bool active() const;
  QString lastError() const;

private:
  MySqlConnection &connection_;
  bool active_ = false;
  QString lastError_;
};
} // namespace infrastructure
