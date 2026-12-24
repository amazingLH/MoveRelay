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
inline bool wantsHelp(const QString &q) {
  return !q.contains(QRegularExpression("不需要|不用帮|无需|自己搬")) &&
         q.contains(QRegularExpression(
             "帮我搬|帮我吗|帮忙|搭把手|帮我一下|帮我抬|有人.{0,6}帮|找人|"
             "搬运搭子|助搬|人手|帮手|有人接单"));
}
inline bool inventory(const QString &q) {
  static const QRegularExpression pattern(
      "空车|空闲|有车|能约|可约|可预约|可以预约|剩余车辆|哪些时段|哪些时间|有.*"
      "车.*吗|"
      "(可用|能用|可以用|能借|可借|能租|能预约|能使用).{0,5}车|车.{0,5}(可用|"
      "能用|可以用|能借|可借|还能用)");
  return q.contains(QRegularExpression("有空|空不空|有没有空|空着|有余车")) || plan(q) || types(q) || q.contains(pattern) ||
         q.contains(QRegularExpression(
             "借.{0,5}车|租.{0,4}车|车.{0,6}(能借|可借|借到|能用|还有吗)|"
             "有推车|有没有.{0,5}车|推车.{0,4}吗|用车.{0,6}吗"));
}
inline bool recent(const QString &q) {
  return q.contains(QRegularExpression(
             "最近|近期|这几天|这两天|现在|当前|眼下|此刻")) &&
         !q.contains(QRegularExpression("今天|明天|后天|[0-9]{4}-"));
}
inline QRegularExpressionMatch vehicleNumber(const QString &q) {
  static const QRegularExpression pattern(
      "([0-9]+) *号 *(?:车|面包车|电动三轮车|推车|轻便推车|平板推车|围栏推车|折叠推车|爬楼推车|电动平板车|小型货车|厢式货车)");
  return pattern.match(q);
}
inline bool matchesVehicle(const O &query,const O &car) {
  const int id=car["cartId"].toInt();
  return (!query["number"].toInt() || query["number"]==id) &&
         (!query["preferred"].toInt() || query["preferred"]==cartType(id));
}
inline O parse(QString q, QString selected) {
  auto d = QDate::currentDate();
  auto day = recent(q)            ? d
             : q.contains("后天") ? d.addDays(2)
             : q.contains("明天") ? d.addDays(1)
             : q.contains("今天") ? d
                                  : QDate::fromString(selected, Qt::ISODate);
  // Never silently fall back to the form date for an explicit calendar date.
  q = q.normalized(QString::NormalizationForm_KC);
  auto number=vehicleNumber(q);
  QString calendar=q;
  if(number.hasMatch()) calendar.remove(number.capturedStart(),number.capturedLength());
  auto date = QRegularExpression("(?<!\\d)(?:(\\d{4})[年/-])?(\\d{1,2})[月/"
                                 "-](\\d{1,2})(?:日|号)?(?!\\d)")
                  .match(calendar);
  const auto bareDay=QRegularExpression("(?<!\\d)(\\d{1,2})(?:号|日)(?!教学楼|车)").match(calendar);
  if (date.hasMatch()) {
    int month = date.captured(2).toInt(), year = date.captured(1).toInt();
    if (!year)
      year = d.year() + int(d.month() == 12 && month == 1);
    day = QDate(year, month, date.captured(3).toInt());
  } else if (bareDay.hasMatch()) {
    day=QDate();
    for(int i=0;i<=7;++i)
      if(d.addDays(i).day()==bareDay.captured(1).toInt()) day=d.addDays(i);
  } else if (calendar.contains(QRegularExpression(
                 "周[一二三四五六日天]|星期|\\d+[月日号](?!车|教学楼|面包车|电动三轮车|推车)|大后天|昨天")))
    day = QDate();
  q=calendar;
  bool evening=q.contains("晚上") || q.contains("今晚");
  int first=evening?20:q.contains("下午")?8:0;
  int last=q.contains("上午")?8:q.contains("下午")?20:daySlots;
  q.replace("十二点", "12点").replace("十一点", "11点").replace("十点", "10点");
  q.replace("两点", "2点");
  for (int i = 1; i < 10; i++)
    q.replace(QString("一二三四五六七八九").mid(i - 1, 1) + "点",
              QString::number(i) + "点");
  auto t = QRegularExpression("(\\d{1,2})(?:点|:|：)(半|\\d{1,2}|["
                              "零一二三四五六七八九十两]+(?=分))?")
               .match(q);
  QString timeError, requestedTime;
  if (t.hasMatch()) {
    int h = t.captured(1).toInt();
    QString raw = t.captured(2);
    bool ok = false;
    int m = raw.toInt(&ok);
    if (raw == "半")
      m = 30;
    else if (!ok && !raw.isEmpty()) {
      auto digits = QString("零一二三四五六七八九");
      int pos = raw.indexOf("十");
      m = pos < 0 ? digits.indexOf(raw.back())
                  : 10 * (pos ? digits.indexOf(raw[0]) : 1) +
                        (raw.endsWith("十") ? 0 : digits.indexOf(raw.back()));
    }
    if (h < 12 && (q.contains("下午") || q.contains("晚上") || q.contains("今晚")))
      h += 12;
    first = (h - 8) * 2 + int(m>=30);
    if (m<0 || m>59) {
      first=-1;
      timeError="分钟应在 00–59 之间，请重新填写时间。";
    } else if (m%30 && h>=8 && h<22)
      requestedTime=QTime(h,m).toString("HH:mm");
    last = first + 1;
  }
  int count =
      q.contains("两小时") || q.contains("2小时")                           ? 4
      : q.contains("90分钟")                                                ? 3
      : q.contains("一小时") || q.contains("1小时") || q.contains("60分钟") ? 2
                                                                            : 1;
  int days = 1;
  if (!date.hasMatch() && recent(q) && !t.hasMatch() &&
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
  else if (q.contains(QRegularExpression("(?<![0-9])[三3]个?小时")))
    count = 6;
  else if (q.contains(
               QRegularExpression("([4-9四五六七八九]|[1-9][0-9]+)个?小时")))
    first = -1;
  auto minutes = QRegularExpression("(\\d+)分钟").match(q);
  if (minutes.hasMatch()) {
    int value = minutes.captured(1).toInt();
    if (value < 30 || value > 180 || value % 30)
      first = -1;
    else
      count = value / 30;
  }
  if (t.hasMatch() &&
      (q.contains("凌晨") || q.contains("夜里")))
    first = -1;
  if (t.hasMatch() && first + count > daySlots)
    first = -1;
  if(number.hasMatch()) q+=" "+number.captured();
  int preferred = 0;
  for (int i : vehicleTypes)
    if (q.contains(cartName(i)) || (i==14 && q.contains("面包")) || (i==10 && q.contains("三轮")) || (i<=3 && q.contains(cartName(i).left(2))))
      preferred = i;
  int id=number.captured(1).toInt();
  if(number.hasMatch() && (id<1 || id>40 || (preferred && cartType(id)!=preferred))) {
    first=-1;
    timeError="请核对车型和车号，当前车号为 1 至 40 号。";
  }
  return {{"date", day.toString(Qt::ISODate)},{"number",id},
          {"plan", plan(q)},
          {"exact", t.hasMatch()},
          {"timeError", timeError},{"requestedTime",requestedTime},{"bareDay",bareDay.hasMatch()},
          {"help", wantsHelp(q)},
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
inline QString helpText(const O &job = {}) {
  if (job.isEmpty())
    return "预约时选择「助搬人数」，提交后在「我的预约」查看接单进度。";
  if (!job["need"].toBool())
    return "这单还没招募帮手。进入「我的预约」，选择该单并点击「发布助搬」。";
  int count = job["count"].toInt(), limit = qMax(1, job["limit"].toInt());
  return count
             ? QString("已有 %1 人接单，计划招募 %2 人。").arg(count).arg(limit)
             : QString("正在招募 %1 人，目前还没有人接单。").arg(limit);
}
inline QString exactAnswer(const O &q, const A &fleet, const A &jobs) {
  auto day = q["date"].toString();
  int k = q["begin"].toInt(), n = q["count"].toInt(),
      preferred = q["preferred"].toInt();
  bool help = q["help"].toBool();
  QString span = day + " " + timeAt(k) + "–" + timeAt(k + n);
  if (QDateTime(QDate::fromString(day, Qt::ISODate),
                QTime(8, 0).addSecs(k * 1800)) <= QDateTime::currentDateTime())
    return span + " 已过开始时间，请换一个未来时段。" +
           (help ? QString("\n• 助搬　") + helpText() : QString());
  QStringList cars;
  for (auto v : fleet) {
    auto c = v.toObject();
    int id = c["cartId"].toInt();
    if (matchesVehicle(q,c) && freeFor(c, k, n))
      cars << QString("%1 号%2").arg(id).arg(cartName(id));
  }
  O conflict;
  for (auto v : jobs) {
    auto j = v.toObject();
    if (j["date"] != day || (!j["mine"].toBool() && !j["helping"].toBool()) ||
        j["state"] == "取消" || j["state"] == "过期" || j["state"] == "完成")
      continue;
    int start = j["slot"].toInt();
    if (start < k + n && start + j["durationSlots"].toInt(1) > k) {
      conflict = j;
      break;
    }
  }
  bool own =
      conflict.value("mine").toBool() && conflict.value("state") == "预约";
  QString summary, details;
  if (own) {
    summary = "你已有重叠预约，请先核对时段";
    details = QString("预约单 %1　%2–%3，%4")
                  .arg(conflict.value("id").toInt())
                  .arg(timeAt(conflict.value("slot").toInt()),
                       timeAt(endSlot(conflict)),
                       cartName(conflict.value("cart").toInt()));
  } else if (!conflict.isEmpty()) {
    summary = "你在这个时段已有安排，请先核对日程";
    details = QString("预约单 %1 与本次用车时间冲突。")
                  .arg(conflict.value("id").toInt());
  } else if (cars.isEmpty()) {
    summary = q["number"].toInt() ? cartLabel(q["number"].toInt())+" 在该时段不可用" : preferred ? "所选车型暂无空车" : "这个时段暂无空车";
    details = q["number"].toInt() ? "请更换车号或时段。" : preferred ? "可切换到自动选车或更换时段。"
                        : "可换个时间，或在满车时提交候补。";
  } else {
    summary = QString("有 %1 辆车可约").arg(cars.size());
    details = cars.join("、") + "。";
  }
  if (help) {
    if (own && conflict.value("count").toInt() > 0)
      summary += "，已有同学接单";
    else if (own && conflict.value("need").toBool())
      summary += "，还没人接单";
    else
      summary += "，助搬要等同学接单";
  }
  QString answer = summary + "。\n• 用车　" + span + "\n• 详情　" + details;
  if (help)
    answer += "\n• 助搬　" + helpText(own ? conflict : O{});
  if (conflict.isEmpty() && !cars.isEmpty())
    answer += "\n• 下一步　尚未锁车，可回复「帮我预约」或进入「路线与预约」。";
  return answer;
}
// Each candidate must fit one cart and the user's entire contiguous interval.
inline QString personalPlan(const O &query, const QMap<QString, A> &dates,
                            const A &jobs) {
  int n = query["count"].toInt();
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
         k < query["end"].toInt() && k + n <= query["end"].toInt() && options.size() < 3; ++k) {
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
        if (matchesVehicle(query,c) &&
            freeFor(c, k, n))
          carts << cartLabel(c["cartId"].toInt());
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
              : "• " + options.join("\n• ") +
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
         k < query["end"].toInt() && k + n <= query["end"].toInt(); ++k) {
      if (QDateTime(day, QTime(8, 0).addSecs(1800 * k)) <= now)
        continue;
      for (const auto &v : it.value()) {
        auto c = v.toObject();
        auto name = cartName(c["cartId"].toInt());
        if (!matchesVehicle(query,c) ||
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
         "• " + lines.join("\n• ") + "\n" + range +
         "，提交时会再次核验库存和个人时间冲突。";
}
inline QString answer(O query, A fleet) {
  QString day = query["date"].toString();
  int n = query["count"].toInt();
  QStringList lines;
  for (int k = query["begin"].toInt(); k < query["end"].toInt() && k + n <= query["end"].toInt();
       k++) {
    if (QDateTime(QDate::fromString(day, Qt::ISODate),
                  QTime(8, 0).addSecs(1800 * k)) <=
        QDateTime::currentDateTime())
      continue;
    QStringList cars;
    for (auto v : fleet) {
      auto c = v.toObject();
      if (matchesVehicle(query,c) &&
          freeFor(c, k, n))
        cars << QString::number(c["cartId"].toInt());
    }
    if (!cars.empty())
      lines << timeAt(k) + "–" + timeAt(k + n) + "  " + cars.join("、") +
                   " 号车";
  }
  if (lines.isEmpty())
    return day + " 所查范围暂无可约车辆，可换个时间或查看候补。";
  auto summary = QString("%1 有 %2 个可选起点，每次用车 %3 分钟。")
                     .arg(day)
                     .arg(lines.size())
                     .arg(n * 30);
  return summary + "\n• " + lines.join("\n• ");
}
inline QString describe(const O &q, const QMap<QString, A> &dates,
                        const A &jobs) {
  if (dates.isEmpty())
    return "未能获取库存，请稍后重试。";
  if (q["exact"].toBool())
    return exactAnswer(q, dates.first(), jobs);
  auto result = q["plan"].toBool()    ? personalPlan(q, dates, jobs)
                : q["types"].toBool() ? typeAnswer(q, dates)
                                      : answer(q, dates.first());
  if (q["help"].toBool()) {
    int i = result.indexOf('\n');
    result.insert(i < 0 ? result.size() : i, "\n• 助搬　" + helpText());
  }
  return result;
}
} // namespace availability
