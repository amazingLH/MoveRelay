#include "domain/dispatch.h"
#include <QtNetwork>
#include <QtSql>
class Hub : public QTcpServer {
  QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE");
  A jobs;
  QStringList log;
  QHash<QTcpSocket *, QString> peers;
  QTimer idle;
  static QByteArray json(O o) {
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
  }
  static QByteArray fingerprint(O request) {
    request.remove("key");
    return QCryptographicHash::hash(json(request), QCryptographicHash::Sha256)
        .toHex();
  }
  void send(QTcpSocket *s, O o) {
    if (s->bytesToWrite() > 2000000) {
      s->abort();
      return;
    }
    s->write(json(o) + "\n");
  }
  void snapshot(QTcpSocket *s, QString ack = {}) {
    if (peers.value(s).isEmpty())
      return;
    send(s, {{"ack", ack},
             {"jobs", visibleJobs(jobs, peers.value(s))},
             {"log", A::fromStringList(log)}});
  }
  void handle(QTcpSocket *s, O r) {
    QString who = peers.value(s);
    if (who.isEmpty()) {
      who = r["token"].toString();
      if (QUuid(who).isNull() || who.size() > 40) {
        s->abort();
        return;
      }
      peers[s] = who;
      return snapshot(s);
    }
    QString key = r["key"].toString();
    if (QUuid(key).isNull())
      return send(s, {{"error", "缺少请求编号"}});
    QSqlQuery q(db);
    q.prepare("SELECT payload FROM seen WHERE actor=? AND k=?");
    q.addBindValue(who);
    q.addBindValue(key);
    if (!q.exec())
      return send(s, {{"error", "读取失败"}});
    if (q.next()) {
      auto previous = q.value(0).toByteArray();
      if (!previous.isEmpty() && previous != fingerprint(r))
        return send(s, {{"error", "请求编号已用于其他操作"}, {"code", 409}});
      return snapshot(s);
    }
    A next = jobs;
    QStringList lines;
    auto err = change(next, r, who, lines);
    if (!err.isEmpty())
      return send(s, {{"error", err}});
    auto updated = log;
    for (auto line : lines)
      updated.prepend(
          QDateTime::currentDateTime().toString("MM-dd HH:mm:ss") + "    " +
          next.at(r["op"] == "book" ? next.size() - 1 : r["id"].toInt() - 1)
              .toObject()["date"]
              .toString() +
          "    " + line);
    while (updated.size() > 80)
      updated.removeLast();
    if (!db.transaction())
      return send(s, {{"error", "数据库忙"}});
    q.prepare("INSERT INTO seen VALUES(?,?,?)");
    q.addBindValue(who);
    q.addBindValue(key);
    q.addBindValue(fingerprint(r));
    bool ok = q.exec();
    q.prepare("REPLACE INTO state VALUES(1,?)");
    q.addBindValue(json({{"jobs", next}, {"log", A::fromStringList(updated)}}));
    if (!ok || !q.exec() || !db.commit()) {
      db.rollback();
      return send(s, {{"error", "写入失败，状态未更新"}});
    }
    jobs = next;
    log = updated;
    for (auto p : peers.keys())
      snapshot(p, p == s ? key : QString());
  }

public:
  bool start(QString path, quint16 port) {
    if (!listen(QHostAddress::LocalHost, port))
      return false;
    db.setDatabaseName(path);
    if (!db.open())
      return false;
    QSqlQuery q(db);
    q.exec("PRAGMA journal_mode=WAL");
    if (!q.exec("CREATE TABLE IF NOT EXISTS seen(actor TEXT,k TEXT,payload "
                "TEXT,PRIMARY KEY(actor,k))") ||
        !q.exec("PRAGMA table_info(seen)"))
      return false;
    bool hasPayload = false;
    while (q.next())
      if (q.value(1).toString() == "payload")
        hasPayload = true;
    if ((!hasPayload && !q.exec("ALTER TABLE seen ADD COLUMN payload TEXT")) ||
        !q.exec("CREATE TABLE IF NOT EXISTS state(id INTEGER PRIMARY KEY,data "
                "BLOB)") ||
        !q.exec("SELECT data FROM state WHERE id=1"))
      return false;
    if (q.next()) {
      auto doc = QJsonDocument::fromJson(q.value(0).toByteArray()).object();
      if (!doc["jobs"].isArray())
        return false;
      jobs = doc["jobs"].toArray();
      for (auto l : doc["log"].toArray())
        log << l.toString();
    }
    if (path == ":memory:" && QCoreApplication::arguments().size() == 6) {
      int data[][4] = {{0, 0, 1, 3}, {0, 1, 4, 2}, {1, 0, 3, 2},
                       {2, 0, 0, 1}, {2, 1, 2, 4}, {2, 2, 3, 1},
                       {3, 1, 1, 3}, {4, 2, 3, 0}, {6, 0, 4, 2}};
      for (auto &a : data)
        change(jobs,
               {{"op", "book"},
                {"date", QDate::currentDate().addDays(1).toString(Qt::ISODate)},
                {"slot", a[0]},
                {"from", a[2]},
                {"to", a[3]},
                {"need", a[2] == 3}},
               QCoreApplication::arguments()[3 + a[1]], log);
    }
    connect(&idle, &QTimer::timeout, this, [] { QCoreApplication::quit(); });
    idle.start(60000);
    connect(this, &QTcpServer::newConnection, this, [this] {
      auto s = nextPendingConnection();
      connect(s, &QTcpSocket::disconnected, this, [this, s] {
        peers.remove(s);
        s->deleteLater();
        if (peers.empty())
          idle.start();
      });
      if (peers.size() >= 32) {
        s->abort();
        return;
      }
      idle.stop();
      peers.insert(s, {});
      s->setReadBufferSize(4096);
      QTimer::singleShot(5000, s, [this, s] {
        if (peers.value(s).isEmpty())
          s->abort();
      });
      connect(s, &QTcpSocket::readyRead, this, [this, s] {
        while (s->canReadLine() && peers.contains(s))
          handle(s, QJsonDocument::fromJson(s->readLine()).object());
        if (s->bytesAvailable() >= 4096)
          s->abort();
      });
    });
    return true;
  }
};
#ifdef MR_IDE
int runLocalService(int argc, char **argv) {
#else
int main(int argc, char **argv) {
#endif
  QCoreApplication app(argc, argv);
  Hub hub;
  if (argc < 3 || !hub.start(app.arguments()[1], app.arguments()[2].toUShort()))
    return 1;
  return app.exec();
}
