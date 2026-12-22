#pragma once
#include "domain/dispatch.h"
namespace availability {
inline bool types(const QString &q) {
  static const QRegularExpression pattern(
      "车型|车.{0,10}(类型|种类|几种|哪种|型号|款式)|"
      "(哪些|哪几|什么|几种|哪种|哪款|几类|哪类).{0,10}车|车有哪|车都有什么|"
      "可用车辆");
  return q.contains(pattern);
}
inline bool plan(const QString &q) {
  return q.contains(QRegularExpression(
      "安排用车|规划用车|用车方案|避开我的|不冲突|避开冲突|空档|适合我的车"));
}
inline bool inventory(const QString &q) {
  static const QRegularExpression pattern(
      "空车|空闲|有车|能约|可约|可预约|可以预约|剩余车辆|哪些时段|哪些时间|有.*"
      "车.*吗|"
      "(可用|能用|可以用|能借|可借|能租|能预约|能使用).{0,5}车|车.{0,5}(可用|"
      "能用|可以用|能借|可借|还能用)");
  return plan(q) || types(q) || q.contains(pattern);
}
inline bool recent(const QString &q) {
  return q.contains(QRegularExpression(
             "最近|近期|这几天|这两天|现在|当前|眼下|此刻")) &&
         !q.contains(QRegularExpression("今天|明天|后天|[0-9]{4}-"));
}
inline O parse(QString q, QString selected) {
  auto d = QDate::currentDate();
  auto day = recent(q)            ? d
             : q.contains("后天") ? d.addDays(2)
             : q.contains("明天") ? d.addDays(1)
             : q.contains("今天") ? d
                                  : QDate::fromString(selected, Qt::ISODate);
  auto iso = QRegularExpression("(\\d{4}-\\d\\d-\\d\\d)").match(q);
  if (iso.hasMatch())
    day = QDate::fromString(iso.captured(1), Qt::ISODate);
  int first = q.contains("下午") ? 8 : 0, last = q.contains("上午") ? 8 : 20;
  q.replace("十二点", "12点").replace("十一点", "11点").replace("十点", "10点");
  q.replace("两点", "2点");
  for (int i = 1; i < 10; i++)
    q.replace(QString("一二三四五六七八九").mid(i - 1, 1) + "点",
              QString::number(i) + "点");
  auto t = QRegularExpression("(\\d{1,2})(?:点|:|：)(半|\\d{1,2})?").match(q);
  if (t.hasMatch()) {
    int h = t.captured(1).toInt(),
        m = t.captured(2) == "半" ? 30 : t.captured(2).toInt();
    if (h < 12 && q.contains("下午"))
      h += 12;
    first = (h - 8) * 2 + (m == 30);
    last = first + 1;
    if (m != 0 && m != 30)
      first = -1;
  }
  int count =
      q.contains("两小时") || q.contains("2小时")                           ? 4
      : q.contains("90分钟")                                                ? 3
      : q.contains("一小时") || q.contains("1小时") || q.contains("60分钟") ? 2
                                                                            : 1;
  int days = 1;
  if (recent(q) && !t.hasMatch() &&
      !q.contains(QRegularExpression("上午|下午|现在|当前|眼下|此刻")))
    days = q.contains("这两天") ? 2 : 3;
  if (q.contains("一个半小时") || q.contains("1.5小时"))
    count = 3;
  else if (q.contains("半小时"))
    count = 1;
  else if (q.contains("两个小时") || q.contains("2个小时") ||
           q.contains("120分钟"))
    count = 4;
  else if (q.contains("一个小时") || q.contains("1个小时"))
    count = 2;
  else if (q.contains(
               QRegularExpression("([3-9三四五六七八九]|[1-9][0-9]+)个?小时")))
    first = -1;
  auto minutes = QRegularExpression("(\\d+)分钟").match(q);
  if (minutes.hasMatch()) {
    int value = minutes.captured(1).toInt();
    if (value < 30 || value > 120 || value % 30)
      first = -1;
    else
      count = value / 30;
  }
  if (t.hasMatch() && first + count > 20)
    first = -1;
  int preferred = 0;
  for (int i = 1; i <= 3; ++i)
    if (q.contains(cartName(i).left(2)))
      preferred = i;
  return {{"date", day.toString(Qt::ISODate)},
          {"plan", plan(q)},
          {"preferred", preferred},
          {"days", days},
          {"types", types(q) || days > 1},
          {"begin", first},
          {"end", last},
          {"count", count}};
}
inline bool freeFor(const O &cart, int start, int count) {
  if (cart["status"] != "available" || !cart["occupiedSlots"].isArray() ||
      cart["cartId"].toInt() <= 0)
    return false;
  const auto busy = cart["occupiedSlots"].toArray();
  for (int j = start; j < start + count; ++j)
    if (busy.contains(j))
      return false;
  return true;
}
// Each candidate must fit one cart and the user's entire contiguous interval.
inline QString personalPlan(const O &query, const QMap<QString, A> &dates,
                            const A &jobs) {
  int n = query["count"].toInt(), preferred = query["preferred"].toInt();
  QStringList options;
  int skipped = 0;
  for (auto day = dates.cbegin(); day != dates.cend(); ++day) {
    QSet<int> busy;
    for (auto v : jobs) {
      auto j = v.toObject();
      if (j["date"] != day.key() ||
          (!j["mine"].toBool() && !j["helping"].toBool()) ||
          j["state"] == "取消" || j["state"] == "过期" || j["state"] == "完成")
        continue;
      auto start = j["slot"].toInt();
      for (int k = start; k < start + j["durationSlots"].toInt(1); ++k)
        busy.insert(k);
    }
    for (int k = query["begin"].toInt();
         k < query["end"].toInt() && k + n <= 20 && options.size() < 3; ++k) {
      if (QDateTime(QDate::fromString(day.key(), Qt::ISODate),
                    QTime(8, 0).addSecs(1800 * k)) <=
          QDateTime::currentDateTime())
        continue;
      bool conflict = false;
      for (int j = k; j < k + n; ++j)
        conflict |= busy.contains(j);
      if (conflict) {
        ++skipped;
        continue;
      }
      QStringList carts;
      for (auto v : day.value()) {
        auto c = v.toObject();
        if ((!preferred || preferred == c["cartId"].toInt()) &&
            freeFor(c, k, n))
          carts << cartName(c["cartId"].toInt());
      }
      if (!carts.isEmpty())
        options << day.key() + "  " + timeAt(k) + "–" + timeAt(k + n) + "  " +
                       carts.join("、");
    }
  }
  return QString(
             "已核对库存、个人预约和助搬，跳过 %1 个冲突起点。未提交预约。\n")
             .arg(skipped) +
         (options.isEmpty()
              ? QString("没有符合条件的时段，请更换车型、日期或缩短时长。")
              : options.join("\n") +
                    "\n请在路线与预约里选择方案，提交时会再次校验。");
}
inline QString typeAnswer(const O &query, const QMap<QString, A> &dates) {
  const int n = query["count"].toInt();
  const auto now = QDateTime::currentDateTime();
  QSet<QString> seen;
  QStringList lines;
  for (auto it = dates.cbegin(); it != dates.cend(); ++it) {
    const auto day = QDate::fromString(it.key(), Qt::ISODate);
    for (int k = query["begin"].toInt();
         k < query["end"].toInt() && k + n <= 20; ++k) {
      if (QDateTime(day, QTime(8, 0).addSecs(1800 * k)) <= now)
        continue;
      for (const auto &v : it.value()) {
        auto c = v.toObject();
        auto name = cartName(c["cartId"].toInt());
        if ((query["preferred"].toInt() && query["preferred"] != c["cartId"]) ||
            seen.contains(name) || !freeFor(c, k, n))
          continue;
        seen.insert(name);
        lines << QString("%1　%2　%3–%4")
                     .arg(name, day.toString("MM/dd"), timeAt(k),
                          timeAt(k + n));
      }
    }
  }
  QString range = dates.firstKey();
  if (dates.size() > 1)
    range += " 至 " + dates.lastKey();
  range += QString(" · 每次 %1 分钟").arg(n * 30);
  if (lines.isEmpty())
    return range + "\n所查时段暂无可约车型，可换个时段再查。";
  return QString("有 %1 种车型可约，以下是各自最早的空闲时段。\n")
             .arg(lines.size()) +
         lines.join("\n") + "\n" + range +
         "，提交时会再次核验库存和个人时间冲突。";
}
inline QString answer(O query, A fleet) {
  QString day = query["date"].toString();
  int n = query["count"].toInt();
  QStringList lines;
  for (int k = query["begin"].toInt(); k < query["end"].toInt() && k + n <= 20;
       k++) {
    if (QDateTime(QDate::fromString(day, Qt::ISODate),
                  QTime(8, 0).addSecs(1800 * k)) <=
        QDateTime::currentDateTime())
      continue;
    QStringList cars;
    for (auto v : fleet) {
      auto c = v.toObject();
      if ((!query["preferred"].toInt() || query["preferred"] == c["cartId"]) &&
          freeFor(c, k, n))
        cars << QString::number(c["cartId"].toInt());
    }
    if (!cars.empty())
      lines << timeAt(k) + "–" + timeAt(k + n) + "  " + cars.join("、") +
                   " 号车";
  }
  return day + " · 校园库存" + "\n" +
         (lines.empty() ? "该范围暂无可约车辆，可换时段或查看候补。"
                        : lines.join("\n") + "\n提交时再核验车位及个人冲突。");
}
} // namespace availability
