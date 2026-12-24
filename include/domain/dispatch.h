#pragma once
#include <QtCore>
using O = QJsonObject;
using A = QJsonArray;
inline constexpr int daySlots = 28;
inline const QList<int> vehicleTypes{1,2,3,10,14,21,25,29,33,37};
inline bool validMobile(const QString &phone) {
  static const QRegularExpression pattern("\\A1(?:3[0-9]|4[5-9]|5[0-35-9]|6[2567]|7[0-8]|8[0-9]|9[0-35-9])[0-9]{8}\\z");
  return pattern.match(phone).hasMatch();
}
inline int cartType(int id) {
  if (id <= 3)
    return id;
  return id <= 5    ? 1
         : id <= 7  ? 2
         : id <= 9  ? 3
         : id <= 13 ? 10
         : id <= 20 ? 14
         : id <= 40 ? 21 + (id - 21) / 4 * 4
                    : id;
}
inline QString cartName(int id) {
  static const QHash<int, QString> types{{0, "自动选车"},    {1, "轻便推车"},
                                         {2, "平板推车"},    {3, "围栏推车"},
                                         {10, "电动三轮车"}, {14, "面包车"}, {21,"折叠推车"}, {25,"爬楼推车"}, {29,"电动平板车"}, {33,"小型货车"}, {37,"厢式货车"}};
  return types.value(cartType(id), "其他车辆");
}
inline QString cartLabel(int id) {
  return id ? cartName(id) + " · " + QString::number(id) + " 号" : "等待分配";
}
inline QStringList places() {
  return {"南门",      "松园宿舍", "竹园宿舍", "快递站",   "北门",   "东门",
          "西门",      "西二门",   "风雨操场", "篮球场",   "田径场", "建筑学馆",
          "文法学馆",  "图书馆",   "信息学馆", "生命学馆", "杏坛",   "食堂",
          "1号教学楼", "一舍",     "二舍",     "三舍",     "四舍",   "五舍"};
}
inline QString timeAt(int slot) {
  return QTime(8, 0).addSecs(slot * 1800).toString("HH:mm");
}
inline int slotCount(const O &j) {
  return qMax(1, j["durationSlots"].toInt(1));
}
inline int endSlot(const O &j) { return j["slot"].toInt() + slotCount(j); }
inline QString label(O j) {
  return QString("预约单 %1  %2–%3  %4 → %5")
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
