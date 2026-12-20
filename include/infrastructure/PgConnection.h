#pragma once
#include <QtCore>

struct PgHandle;

namespace infrastructure {
struct PgConfig {
  QString host = "127.0.0.1";
  quint16 port = 5432;
  QString database = "moverelay_dev";
  QString user = "moverelay_app";
  QString password;
  static PgConfig fromEnvironment();
};

struct PgResult {
  bool ok = false;
  unsigned int errorCode = 0;
  QString error;
  QVector<QVariantList> rows;
  quint64 affectedRows = 0;
  quint64 insertId = 0;
};

class PgConnection {
public:
  explicit PgConnection(PgConfig config);
  ~PgConnection();
  PgConnection(const PgConnection &) = delete;
  PgConnection &operator=(const PgConnection &) = delete;

  bool open();
  bool isOpen() const;
  QString lastError() const;
  PgResult execute(const QString &sql, const QVariantList &parameters = {});

private:
  PgResult transactionCommand(const QString &sql);
  friend class PgTransaction;

  PgConfig config_;
  PgHandle *handle_ = nullptr;
  QString lastError_;
};

class PgTransaction {
public:
  explicit PgTransaction(PgConnection &connection);
  ~PgTransaction();
  PgTransaction(const PgTransaction &) = delete;
  PgTransaction &operator=(const PgTransaction &) = delete;

  bool begin();
  bool commit();
  void rollback();
  bool active() const;
  QString lastError() const;

private:
  PgConnection &connection_;
  bool active_ = false;
  QString lastError_;
};
} // namespace infrastructure
