#pragma once
#include "domain/dispatch.h"
namespace availability {
inline O parse(QString q, QString selected) {
  auto d = QDate::currentDate();
  auto day = q.contains("后天")   ? d.addDays(2)
             : q.contains("明天") ? d.addDays(1)
             : q.contains("今天") ? d
                                  : QDate::fromString(selected, Qt::ISODate);
  auto iso = QRegularExpression("(\\d{4}-\\d\\d-\\d\\d)").match(q);
  if (iso.hasMatch())
    day = QDate::fromString(iso.captured(1), Qt::ISODate);
  int first = q.contains("下午") ? 8 : 0, last = q.contains("上午") ? 8 : 20;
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
  return {{"date", day.toString(Qt::ISODate)},
          {"begin", first},
          {"end", last},
          {"count", count}};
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
      if (c["status"] != "available")
        continue;
      bool free = true;
      for (int j = k; j < k + n; j++)
        if (c["occupiedSlots"].toArray().contains(j))
          free = false;
      if (free)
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
