#include "dispatch.h"
int choose(const A &jobs, O req) {
  int best = -1, score = -1;
  for (int cart = 1; cart <= 3; cart++) {
    int points = 0;
    bool free = true;
    for (auto v : jobs) {
      auto j = v.toObject();
      if (j["cart"] != cart || j["state"] == "取消" || j["date"] != req["date"])
        continue;
      int delta = j["slot"].toInt() - req["slot"].toInt();
      if (delta == 0) {
        free = false;
        break;
      }
      if ((delta == -1 && j["to"] == req["from"]) ||
          (delta == 1 && j["from"] == req["to"]))
        points++;
    }
    if (free && points > score) {
      score = points;
      best = cart;
    }
  }
  return best;
}
static bool busy(A jobs, O req, QString who) {
  for (auto v : jobs) {
    auto j = v.toObject();
    if (j["date"] == req["date"] && j["slot"] == req["slot"] &&
        j["state"] != "取消" && (j["owner"] == who || j["helper"] == who))
      return true;
  }
  return false;
}
QString change(A &jobs, O req, QString who, QStringList &log) {
  QString op = req["op"].toString();
  if (op == "book") {
    int f = req["from"].toInt(-1), t = req["to"].toInt(-1),
        s = req["slot"].toInt(-1);
    auto date = QDate::fromString(req["date"].toString(), Qt::ISODate);
    if (f < 0 || f >= 5 || t < 0 || t >= 5 || f == t || s < 0 || s >= 20 ||
        !date.isValid() ||
        date.toString(Qt::ISODate) != req["date"].toString() ||
        date < QDate::currentDate() || date > QDate::currentDate().addDays(7) ||
        QDateTime(date, QTime(8, 0).addSecs(1800 * s)) <=
            QDateTime::currentDateTime())
      return "路线无效或预约时段已过";
    if (busy(jobs, req, who))
      return "你在该时段已有安排";
    if (jobs.size() >= 1500)
      return "本地演示库已满";
    int c = choose(jobs, req);
    O j{{"id", jobs.size() + 1},
        {"date", req["date"]},
        {"from", f},
        {"to", t},
        {"slot", s},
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
  if (op == "help" && !mine && state == "预约" && j["need"].toBool() &&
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
             (op == "help"    ? "已接助搬"
              : op == "leave" ? "退出助搬"
                              : j["state"].toString());
  if (op == "cancel" && state == "预约") {
    for (int n = 0; n < jobs.size(); n++) {
      O p = jobs[n].toObject();
      if (p["date"] == j["date"] && p["slot"] == j["slot"] &&
          p["state"] == "候补") {
        p["cart"] = j["cart"];
        p["state"] = "预约";
        jobs[n] = p;
        log << label(p) + " · 候补转正";
        break;
      }
    }
  }
  return {};
}
A visibleJobs(A jobs, QString who) {
  for (int i = 0; i < jobs.size(); i++) {
    auto j = jobs[i].toObject();
    j["mine"] = j.take("owner") == who;
    j["helping"] = j.take("helper") == who;
    j["matched"] = jobs[i].toObject().contains("helper");
    jobs[i] = j;
  }
  return jobs;
}
