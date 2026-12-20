#pragma once
#include <QtCore>
using O = QJsonObject;
using A = QJsonArray;
inline QString cartName(int id) {
  return QStringList{"自动选车", "轻便推车", "平板推车", "围栏推车"}.value(
      id, QString("推车 %1").arg(id));
}
inline QStringList places() {
  return {"南门", "松园宿舍", "竹园宿舍", "快递站", "北门"};
}
inline QString timeAt(int slot) {
  return QTime(8, 0).addSecs(slot * 1800).toString("HH:mm");
}
inline int slotCount(const O &j) {
  return qMax(1, j["durationSlots"].toInt(1));
}
inline int endSlot(const O &j) { return j["slot"].toInt() + slotCount(j); }
inline QString label(O j) {
  return QString("#%1  %2–%3  %4 → %5")
      .arg(j["id"].toInt())
      .arg(timeAt(j["slot"].toInt()), timeAt(endSlot(j)),
           places()[j["from"].toInt()], places()[j["to"].toInt()]);
}
int choose(const A &jobs, O req, int ignoreId = -1,
           const QVector<int> &availableCarts = {});
QString validateBooking(const O &req,
                        const QDateTime &now = QDateTime::currentDateTime());
QString change(A &jobs, O req, QString who, QStringList &log);
A visibleJobs(A jobs, QString who);
