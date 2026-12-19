#pragma once
#include <QtCore>
using O = QJsonObject;
using A = QJsonArray;
inline QStringList places() {
  return {"南门", "松园宿舍", "竹园宿舍", "快递站", "北门"};
}
inline QString timeAt(int slot) {
  return QTime(8, 0).addSecs(slot * 1800).toString("HH:mm");
}
inline QString label(O j) {
  return QString("#%1  %2–%3  %4 → %5")
      .arg(j["id"].toInt())
      .arg(timeAt(j["slot"].toInt()), timeAt(j["slot"].toInt() + 1),
           places()[j["from"].toInt()], places()[j["to"].toInt()]);
}
int choose(const A &jobs, O req);
QString change(A &jobs, O req, QString who, QStringList &log);
A visibleJobs(A jobs, QString who);
