#include "planner.h"
#define CHECK(x)                                                               \
  if (!(x)) {                                                                  \
    qCritical() << #x;                                                         \
    return 1;                                                                  \
  }
int main() {
  A a;
  QStringList log;
  O b{{"op", "book"},
      {"date", QDate::currentDate().addDays(1).toString(Qt::ISODate)},
      {"from", 0},
      {"to", 1},
      {"slot", 2},
      {"need", true}};
  for (auto who : {"a", "b", "c", "d", "e"}) {
    CHECK(change(a, b, who, log).isEmpty())
  }
  CHECK(!change(a, b, "a", log).isEmpty())
  CHECK(a[3].toObject()["state"] == "候补")
  auto act = [&](QString op, int id, QString who) {
    return change(a, {{"op", op}, {"id", id}}, who, log).isEmpty();
  };
  CHECK(!act("cancel", 1, "z"))
  CHECK(act("cancel", 2, "b"))
  CHECK(a[3].toObject()["cart"] == 2 && a[4].toObject()["cart"] == 0)
  CHECK(!act("help", 1, "d"))
  CHECK(act("help", 1, "f"))
  CHECK(!act("help", 1, "g"))
  CHECK(act("leave", 1, "f"))
  CHECK(!visibleJobs(a, "a").first().toObject().contains("owner"))
  CHECK(!act("finish", 1, "a") && act("start", 1, "a") && act("finish", 1, "a"))
  b["slot"] = 3;
  b["from"] = 1;
  b["to"] = 0;
  CHECK(choose(a, b) == 1)
  b["from"] = 0;
  CHECK(!change(a, b, "a", log).isEmpty())
  A sample;
  for (int i = 0; i < 4; i++)
    sample.append(O{{"id", i + 1},
                    {"cart", i % 2 + 1},
                    {"date", "x"},
                    {"slot", i / 2},
                    {"from", i < 2 ? 0 : 4 - i},
                    {"to", i < 2 ? i + 1 : 0}});
  auto report = plan::solve(sample, "x");
  CHECK(report.actual == 0 && report.baseline == 0 && report.optimal == 2)
  CHECK(plan::solve({}, "x").best.size() == 20)
}
