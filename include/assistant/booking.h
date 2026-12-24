#pragma once
#include "assistant/availability.h"
namespace peach {
// A short-lived proposal, never reconstructed from model output or chat
// history.
struct Proposal {
  O body;
  bool drafting = false, ready = false;
  QElapsedTimer age;
  void clear() {
    body = O{};
    drafting = ready = false;
    age.invalidate();
  }
  bool expired() const { return age.isValid() && age.elapsed() > 300000; }
  static bool wantsBooking(const QString &q) {
    if (q.contains(QRegularExpression("帮我租|给我租|我要租|帮我订一辆")) &&
        !q.contains(QRegularExpression("不要|不想|不用|取消|怎么|如何|别帮"))) return true;
    return !q.contains(QRegularExpression(
               "不要|先别|不想|取消|撤销|怎么|如何|查询|查一下|能不能|可否|"
               "可以吗|能借到吗|能约吗|我的预约|确认补位|改期|已预约|[？?]")) &&
           q.contains(QRegularExpression(
               "帮我.{0,14}(预约|预订|订车|借.{0,4}车)|我(?:要|想|想要).{0,15}("
               "借|预约|"
               "订车)|^(预约|预订|借车|订车|就订|提交预约|分配车辆)|给我.{0,8}("
               "借|订|约)|帮我约|明天.{0,8}预约一"));
  }
  QString update(const QString &q, bool book) {
    if (expired())
      clear();
    ready = false;
    auto parsed = availability::parse(q, body.value("date").toString());
    bool explicitDay = parsed["bareDay"].toBool() || q.contains(QRegularExpression(
        "今天|明天|后天|昨天|\\d+月|\\d+[-/]\\d+|星期|周[一二三四五六日天]"));
    if (explicitDay && !drafting && !book)
      clear();
    if (explicitDay)
      body["date"] = parsed["date"];
    if (parsed["exact"].toBool()) {
      body.remove("slot");
      if (parsed["begin"].toInt() >= 0 && parsed["end"].toInt() <= daySlots)
        body["slot"] = parsed["begin"];
    }
    if (q.contains("小时") || q.contains("分钟"))
      body["durationSlots"] = parsed["count"];
    if (parsed["preferred"].toInt() || q.contains("自动选车"))
      body["preferredCart"] = parsed["preferred"];
    body["requiredType"] = body.value("preferredCart").toInt();
    auto number = availability::vehicleNumber(q);
    if (number.hasMatch()) {
      int id = number.captured(1).toInt();
      if (id < 1 || id > 40)
        return "请核对车号，目前为 1 至 40 号。";
      if (parsed["preferred"].toInt() &&
          cartType(id) != parsed["preferred"].toInt())
        return "车型与车号不一致，请在用车时刻表核对。";
      body["requiredCart"] = id;
      body["requiredType"] = cartType(id);
      body["preferredCart"] = cartType(id);
    } else if (parsed["preferred"].toInt() || q.contains("自动选车"))
      body.remove("requiredCart");
    int from = -1, to = -1;
    auto stations = places();
    QVector<QPair<int, int>> points;
    for (int i = 0; i < stations.size(); ++i) {
      if (i>0 && i<4) continue;
      int pos = q.indexOf(stations.at(i));
      if (pos >= 0)
        points.append(qMakePair(pos, i));
    }
    std::sort(points.begin(), points.end());
    if (points.size() == 2) {
      from = points.first().second;
      to = points.last().second;
    } else if (points.size() == 1) {
      if (q.contains("到") || q.contains("终点") || q.contains("目的地") ||
          body.contains("from") && !q.contains("从"))
        to = points.first().second;
      else
        from = points.first().second;
    }
    if (from >= 0)
      body["from"] = from;
    if (to >= 0)
      body["to"] = to;
    if (q.contains(QRegularExpression("不用帮|不需要|无需|自己搬")))
      body["need"] = false;
    else if (availability::wantsHelp(q) || q.contains("帮我推") ||
             q.contains("帮推")) {
      body["need"] = true;
      auto num =
          QRegularExpression("([0-9]+|[一二两三四五六七八])个?(?:人|同学|位)")
              .match(q)
              .captured(1);
      if (!num.isEmpty()) {
        int n = num.toInt();
        if (!n)
          n = QString("零一二三四五六七八").indexOf(num.replace("两", "二"));
        body["helperLimit"] = n;
      }
    }
    drafting = book || drafting;
    age.start();
    if (!parsed["timeError"].toString().isEmpty())
      return parsed["timeError"].toString();
    if (parsed["begin"].toInt() < 0 || parsed["end"].toInt() > daySlots) {
      body.remove("slot");
      return "请选择 08:00–22:00 内的整点或半点，时长为 30 至 180 "
             "分钟。";
    }
    if (!drafting)
      return {};
    auto date = QDate::fromString(body.value("date").toString(), Qt::ISODate);
    if (!date.isValid() || date < QDate::currentDate() ||
        date > QDate::currentDate().addDays(7))
      return "请提供今天至七天内的用车日期，例如「明天」。";
    if (!body.contains("slot"))
      return "请告诉我具体的开始时间，例如「上午十点半」。";
    int start = body.value("slot").toInt(),
        count = body.value("durationSlots").toInt(1);
    if (start + count > daySlots ||
        QDateTime(date, QTime(8, 0).addSecs(start * 1800)) <=
            QDateTime::currentDateTime())
      return "该时段已过或超过 22:00，请重新选择时间。";
    if (!body.contains("from") || !body.contains("to") ||
        body.value("from") == body.value("to"))
      return "还需确认起点和终点，请回复「南门到图书馆」这样的路线。\n• "
             "站点　" +
             (QStringList{"南门"} + stations.mid(4)).join("、");
    int helpers =
        body.value("need").toBool() ? body.value("helperLimit").toInt(1) : 0;
    if (body.value("need").toBool() && (helpers < 1 || helpers > 8))
      return "请重新填写助搬人数，例如「需要 2 人助搬」，可选 1 至 8 人。";
    body["helperLimit"] = qMax(1, helpers);
    body["need"] = helpers > 0;
    body["durationSlots"] = count;
    body["preferredCart"] = body.value("preferredCart").toInt();
    body["alternatives"] = A{};
    body["note"] = "";
    body["confirm"] = false;
    ready = true;
    return QString("请核对预约，回复「确认预约」提交，或回复「放弃」取消草稿。"
                   "\n• 时间　%1 %2–%3\n• 路线　%4 → %5\n• 需求　%6，%7\n• "
                   "%8")
        .arg(date.toString(Qt::ISODate), timeAt(start), timeAt(start + count),
             stations.at(body.value("from").toInt()),
             stations.at(body.value("to").toInt()),
             body.value("requiredCart").toInt()
                 ? cartLabel(body.value("requiredCart").toInt())
                 : cartName(body.value("preferredCart").toInt()),
             helpers ? QString("需要 %1 人助搬").arg(helpers)
                     : QString("自行搬运"),
             body.value("requiredCart").toInt() ? QString("仅提交所选车号，提交时再次核验库存。")
                 : QString("按所选车型分配，满车时可能进入候补。"));
  }
};
} // namespace peach
