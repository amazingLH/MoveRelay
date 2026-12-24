#include "domain/dispatch.h"
static bool overlaps(const O &a, const O &b) {
  return a["date"] == b["date"] && a["slot"].toInt() < endSlot(b) &&
         b["slot"].toInt() < endSlot(a);
}
static bool active(const O &j) { return j["state"].toString() != "取消"; }
int choose(const A &jobs, O req, int ignoreId,
           const QVector<int> &availableCarts) {
  int best = -1, score = -1;
  const auto carts =
      availableCarts.isEmpty() ? QVector<int>{1, 2, 3} : availableCarts;
  for (int cart : carts) {
    const int required = req["requiredCart"].toInt(),
              type = req["requiredType"].toInt();
    if ((required && required != cart) || (type && type != cartType(cart)) ||
        (!required && !type && cart >= 10))
      continue;
    // Prefer a requested vehicle only when the entire interval is available.
    int points = cart == req["preferredCart"].toInt() ? jobs.size() + 1 : 0;
    bool free = true;
    for (auto v : jobs) {
      auto j = v.toObject();
      if (j["id"].toInt() == ignoreId || j["cart"] != cart || !active(j) ||
          j["date"] != req["date"])
        continue;
      if (overlaps(j, req)) {
        free = false;
        break;
      }
      if ((endSlot(j) == req["slot"].toInt() && j["to"] == req["from"]) ||
          (j["slot"].toInt() == endSlot(req) && j["from"] == req["to"]))
        points++;
    }
    if (free && points > score) {
      score = points;
      best = cart;
    }
  }
  return best;
}
static bool busy(const A &jobs, const O &req, const QString &who,
                 int ignoreId = -1) {
  for (auto v : jobs) {
    auto j = v.toObject();
    if (j["id"].toInt() != ignoreId && active(j) && overlaps(j, req) &&
        (j["owner"] == who || j["helper"] == who))
      return true;
  }
  return false;
}
QString validateBooking(const O &req, const QDateTime &now) {
  int f = req["from"].toInt(-1), t = req["to"].toInt(-1),
      s = req["slot"].toInt(-1), duration = req["durationSlots"].toInt(1);
  auto date = QDate::fromString(req["date"].toString(), Qt::ISODate);
  if (f < 0 || f >= places().size() || t < 0 || t >= places().size() ||
      f == t || s < 0 || s >= daySlots || duration < 1 || s + duration > daySlots ||
      !date.isValid() || date.toString(Qt::ISODate) != req["date"].toString() ||
      date < now.date() || date > now.date().addDays(7) ||
      QDateTime(date, QTime(8, 0).addSecs(1800 * s), now.timeSpec()) <= now)
    return "路线、连续时长无效或预约时段已过";
  return {};
}
static void promote(A &jobs, const O &released, QStringList &log) {
  for (int n = 0; n < jobs.size(); n++) {
    O p = jobs[n].toObject();
    if (p["state"] != "候补" || !overlaps(p, released))
      continue;
    int cart = choose(jobs, p, p["id"].toInt());
    if (cart < 0) {
      log << label(p) + " · 候补跳过：完整区间仍无同一车辆";
      continue;
    }
    p["cart"] = cart;
    p["state"] = "预约";
    jobs[n] = p;
    log << label(p) + " · 候补转正";
  }
}
QString change(A &jobs, O req, QString who, QStringList &log) {
  QString op = req["op"].toString();
  if (op == "book") {
    QString error = validateBooking(req);
    if (!error.isEmpty())
      return error;
    if (busy(jobs, req, who))
      return "你在该时段已有安排";
    if (jobs.size() >= 1500)
      return "本地演示库已满";
    int c = choose(jobs, req);
    O j{{"id", jobs.size() + 1},
        {"date", req["date"]},
        {"from", req["from"]},
        {"to", req["to"]},
        {"slot", req["slot"]},
        {"durationSlots", req["durationSlots"].toInt(1)},
        {"owner", who},
        {"need", req["need"].toBool()},
        {"state", c < 0 ? "候补" : "预约"},
        {"cart", qMax(0, c)}};
    jobs.append(j);
    log << label(j) + " · " + j["state"].toString();
    return {};
  }
  int i = req["id"].toInt() - 1;
  if (i < 0 || i >= jobs.size())
    return "订单不存在";
  O j = jobs[i].toObject();
  QString state = j["state"].toString();
  bool mine = j["owner"] == who;
  if (op == "reschedule") {
    if (!mine || (state != "预约" && state != "候补"))
      return "当前订单不能改期";
    O changed = j;
    for (auto key : {"date", "from", "to", "slot", "durationSlots"})
      if (req.contains(key))
        changed[key] = req[key];
    QString error = validateBooking(changed);
    if (!error.isEmpty())
      return error + "，原预约未修改";
    if (busy(jobs, changed, who, j["id"].toInt()))
      return "你在目标时段已有安排，原预约未修改";
    if (j.contains("helper") &&
        busy(jobs, changed, j["helper"].toString(), j["id"].toInt()))
      return "助搬成员在目标时段已有安排，原预约未修改";
    changed["preferredCart"] = req["preferredCart"].toInt();
    int cart = choose(jobs, changed, j["id"].toInt());
    if (cart < 0 && state == "预约")
      return "目标区间无车，已保留原单";
    changed.remove("preferredCart");
    changed["cart"] = qMax(0, cart);
    changed["state"] = cart < 0 ? "候补" : "预约";
    jobs[i] = changed;
    log << label(changed) + " · 改期" + changed["state"].toString();
    bool released =
        state == "预约" && j["cart"].toInt() > 0 &&
        (j["date"] != changed["date"] || j["slot"] != changed["slot"] ||
         slotCount(j) != slotCount(changed) || j["cart"] != changed["cart"]);
    if (released)
      promote(jobs, j, log);
    return {};
  }
  if (op == "withdraw" || op == "recruit") {
    if (!mine || state != "预约" || j.contains("helper"))
      return "仅发起人可修改未接单的预约，请先让助搬人退出";
    if (j["need"].toBool() == (op == "recruit"))
      return "需求状态未改变";
    j["need"] = op == "recruit";
  } else if (op == "handoff") {
    if (!mine || state != "搬运中" || j["verified"].toBool())
      return "请取车后由本人核实一次";
    bool ok = false;
    for (auto v : jobs) {
      auto prev = v.toObject();
      if (prev["date"] == j["date"] && prev["cart"] == j["cart"] &&
          prev["state"] == "完成" && endSlot(prev) == j["slot"].toInt() &&
          prev["to"] == j["from"])
        ok = true;
    }
    if (!ok)
      return "需上一时段同车在你的出发地完成归还";
    j["verified"] = true;
  } else if (op == "help" && !mine && state == "预约" && j["need"].toBool() &&
             !j.contains("helper") && !busy(jobs, j, who))
    j["helper"] = who;
  else if (op == "leave" && j["helper"] == who && state == "预约")
    j.remove("helper");
  else if (op == "start" && mine && state == "预约") {
    for (auto v : jobs) {
      auto p = v.toObject();
      if (p["cart"] == j["cart"] && p["state"] == "搬运中")
        return "这辆车尚未归还";
    }
    j["state"] = "搬运中";
  } else if (op == "finish" && mine && state == "搬运中")
    j["state"] = "完成";
  else if (op == "cancel" && mine && (state == "预约" || state == "候补"))
    j["state"] = "取消";
  else
    return "状态已变、时段冲突或无操作权限";
  jobs[i] = j;
  log << label(j) + " · " +
             (op == "withdraw"  ? "已撤销助搬，保留用车"
              : op == "recruit" ? "已发布助搬"
              : op == "handoff" ? "已核实原地交接"
              : op == "help"    ? "已接助搬"
              : op == "leave"   ? "退出助搬"
                                : j["state"].toString());
  if (op == "cancel" && state == "预约")
    promote(jobs, j, log);
  return {};
}
A visibleJobs(A jobs, QString who) {
  QHash<QString, int> queues;
  for (int i = 0; i < jobs.size(); i++) {
    auto j = jobs[i].toObject();
    if (j["state"] == "候补")
      j["position"] = ++queues[j["date"].toString() + "/" +
                               QString::number(j["slot"].toInt())];
    j["mine"] = j.take("owner") == who;
    j["helping"] = j.take("helper") == who;
    j["matched"] = j.contains("limit")
                       ? j["count"].toInt() >= j["limit"].toInt()
                       : jobs[i].toObject().contains("helper");
    jobs[i] = j;
  }
  return jobs;
}
