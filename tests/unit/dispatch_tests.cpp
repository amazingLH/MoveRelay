#include "assistant/booking.h"
#include "assistant/stream.h"
#include "assistant/availability.h"
#include "domain/planner.h"
#include <cstdio>
#define CHECK(x)                                                               \
  if (!(x)) {                                                                  \
    std::fprintf(stderr, "CHECK failed at line %d: %s\n", __LINE__, #x);       \
    return 1;                                                                  \
  }
int main() {
  {
    QByteArray wire=R"(data: {"choices":[{"delta":{"content":"桃桃"}}]}

data: {"choices":[],"usage":{"total_tokens":7}}

data: [DONE]

)";
    for(int split=0;split<=wire.size();++split){
      peach::Stream stream;
      stream.feed(wire.left(split));stream.feed(wire.mid(split));
      CHECK(!stream.result().isEmpty() && stream.text=="桃桃" && stream.usage["total_tokens"]==7)
    }
    peach::Stream tool;
    tool.feed(R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"name":"campus_action","arguments":"{\"command\":"}}]}}]}
data: {"choices":[{"delta":{"tool_calls":[{"index":0,"function":{"arguments":"\"查候补\"}"}}]}}]}
)");
    CHECK(tool.result().isEmpty())
    tool.feed("data: [DONE]\r\n");
    CHECK(!tool.result().isEmpty() && tool.name=="campus_action" && QJsonDocument::fromJson(tool.args.toUtf8()).object()["command"]=="查候补")
    CHECK(!peach::readCommand("取消预约 #1") && peach::readCommand("详情 #1"))
    peach::Stream damaged;
    damaged.feed("data: broken\ndata: [DONE]\n");
    CHECK(damaged.result().isEmpty())
    peach::Proposal draft;
    CHECK(!peach::Proposal::wantsBooking("我想查一下明天有没有车"))
    CHECK(peach::Proposal::wantsBooking("帮我预约"))
    CHECK(draft.update("明天上午十点十分我要借用一个推车，然后有没有人能帮我推一下",true).contains("起点"))
    CHECK(!draft.ready&&draft.body.value("slot")==4)
    peach::Proposal fruit;
    auto target=QDate::currentDate().addDays(3);
    fruit.update(QString("帮我预约面包车，我%1号下午一点十分要去搬水果").arg(target.day()),true);
    CHECK(fruit.body.value("date")==target.toString(Qt::ISODate)&&fruit.body.value("slot")==10&&fruit.body.value("requiredType")==14)
    CHECK(availability::parse("下午一点五十九分",{})["begin"]==11)
    CHECK(availability::parse("13:60",{})["begin"].toInt()<0)
    CHECK(draft.update("改到十点半",false).contains("起点"))
    CHECK(draft.update("南门到图书馆，需要2人助搬",false).contains("确认预约"))
    CHECK(draft.ready&&draft.body.value("slot")==5&&draft.body.value("helperLimit")==2)
    CHECK(draft.update("改成99号车",false).contains("车号") && !draft.ready)
    draft.clear();
    CHECK(!draft.ready&&draft.body.isEmpty())
    QString prompt="我12月23日下午三点半借个推车，能借到吗，然后有人能帮我吗";
    auto parsed=availability::parse(prompt,"2026-12-26");
    CHECK(availability::inventory(prompt)&&parsed["help"].toBool()&&parsed["exact"].toBool())
    CHECK(parsed["date"].toString().endsWith("-12-23")&&parsed["begin"]==15)
    CHECK(availability::parse("2月31日借车","2026-12-26")["date"].toString().isEmpty())
    auto future=QDate::currentDate().addDays(1).toString(Qt::ISODate);
    parsed["date"]=future;
    A freeCars{O{{"cartId",1},{"status","available"},{"occupiedSlots",A{}}}};
    auto numbered=availability::parse("明天下午三点 4 号车有空吗",{});
    CHECK(numbered["number"]==4 && numbered["begin"]==14 && numbered["date"]==future)
    CHECK(availability::exactAnswer(numbered,freeCars,{}).contains("不可用"))
    CHECK(availability::parse("明天晚上有车吗",{})["begin"]==20)
    CHECK(availability::parse("明天下午有车吗",{})["end"]==20)
    CHECK(availability::parse("明天21:30 33号小型货车",{})["number"]==33)
    CHECK(availability::parse("明天21:30 33号面包车",{})["begin"]==-1)
    auto reply=availability::exactAnswer(parsed,freeCars,{});
    CHECK(reply.contains("1 辆")&&reply.contains("15:30–16:00")&&reply.contains("等同学接单"))
    CHECK(availability::exactAnswer(parsed,{},{}).contains("暂无空车"))
    O existing{{"date",future},{"mine",true},{"state","预约"},{"slot",15},{"durationSlots",1},{"cart",1},{"need",true},{"limit",2},{"count",1},{"id",7}};
    CHECK(availability::exactAnswer(parsed,{},A{existing}).contains("已有 1 人接单"))
    existing["count"]=0;
    CHECK(availability::exactAnswer(parsed,{},A{existing}).contains("还没有人接单"))
    const auto query=availability::parse("明天下午规划用车一个小时，平板推车",{});
    auto day=query["date"].toString();
    CHECK(query["plan"].toBool()&&query["count"]==2&&query["preferred"]==2)
    A carts{O{{"cartId",2},{"status","available"},{"occupiedSlots",A{9}}}};
    A jobs{O{{"helping",true},{"slot",10},{"durationSlots",2},{"date",day}}};
    auto answer=availability::personalPlan(query,{{day,carts}},jobs);
    CHECK(answer.contains("14:00")&&!answer.contains("12:00")&&!answer.contains("13:00"))
    CHECK(availability::parse("明天21:30用车一小时",{})["begin"].toInt()<0)
    CHECK(availability::parse("明天45分钟",{})["begin"].toInt()<0)
  }
  A a;
  QStringList log;
  O b{{"op", "book"},
      {"date", QDate::currentDate().addDays(1).toString(Qt::ISODate)},
      {"from", 0},
      {"to", 1},
      {"slot", 2},
      {"need", true}};
  O pref = b;
  pref["preferredCart"] = 3;
  CHECK(choose({}, pref) == 3)
  CHECK(choose({}, pref, -1, {1, 2}) == 1)
  O occupied = b;
  occupied["cart"] = 3;
  occupied["state"] = "预约";
  CHECK(choose(A{occupied}, pref) == 1)
  for (auto who : {"a", "b", "c", "d", "e"}) {
    CHECK(change(a, b, who, log).isEmpty())
  }
  CHECK(!change(a, b, "a", log).isEmpty())
  CHECK(a[3].toObject()["state"] == "候补")
  auto act = [&](QString op, int id, QString who) {
    return change(a, {{"op", op}, {"id", id}}, who, log).isEmpty();
  };
  CHECK(!act("withdraw", 1, "z"))
  CHECK(act("withdraw", 1, "a"))
  CHECK(a[0].toObject()["cart"] == 1 && a[0].toObject()["state"] == "预约")
  CHECK(!act("help", 1, "z"))
  CHECK(act("recruit", 1, "a"))
  CHECK(visibleJobs(a, "d").at(3).toObject()["position"] == 1)
  CHECK(visibleJobs(a, "e").at(4).toObject()["position"] == 2)
  CHECK(!act("cancel", 1, "z"))
  CHECK(act("cancel", 2, "b"))
  CHECK(a[3].toObject()["cart"] == 2 && a[4].toObject()["cart"] == 0)
  CHECK(!act("help", 1, "d"))
  CHECK(act("help", 1, "f"))
  CHECK(!act("withdraw", 1, "a"))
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

  A multi;
  O longBook{{"op", "book"},
             {"date", QDate::currentDate().addDays(1).toString(Qt::ISODate)},
             {"from", 0},
             {"to", 1},
             {"slot", 4},
             {"durationSlots", 2},
             {"need", false}};
  CHECK(change(multi, longBook, "long", log).isEmpty())
  CHECK(multi[0].toObject()["cart"].toInt() > 0)
  auto personalConflict = longBook;
  personalConflict["slot"] = 5;
  personalConflict["durationSlots"] = 1;
  CHECK(!change(multi, personalConflict, "long", log).isEmpty())
  auto otherSlot = longBook;
  otherSlot["slot"] = 8;
  CHECK(change(multi, otherSlot, "long", log).isEmpty())
  auto original = multi[0].toObject();
  CHECK(!change(multi,
                {{"op", "reschedule"},
                 {"id", 1},
                 {"date", longBook["date"]},
                 {"from", 0},
                 {"to", 1},
                 {"slot", 8},
                 {"durationSlots", 2}},
                "long", log)
             .isEmpty())
  CHECK(multi[0].toObject() == original)
  CHECK(change(multi,
               {{"op", "reschedule"},
                {"id", 1},
                {"date", longBook["date"]},
                {"from", 0},
                {"to", 1},
                {"slot", 10},
                {"durationSlots", 2}},
               "long", log)
            .isEmpty())
  CHECK(multi[0].toObject()["slot"] == 10)
  CHECK(multi[0].toObject()["state"] == "预约")
  original = multi[0].toObject();
  CHECK(!change(multi,
                {{"op", "reschedule"},
                 {"id", 1},
                 {"slot", 27},
                 {"durationSlots", 2}},
                "long", log)
             .isEmpty())
  CHECK(multi[0].toObject() == original)

  A matched;
  auto matchedBook = longBook;
  matchedBook["need"] = true;
  CHECK(change(matched, matchedBook, "owner", log).isEmpty())
  CHECK(change(matched, {{"op", "help"}, {"id", 1}}, "helper", log).isEmpty())
  auto helperBooking = longBook;
  helperBooking["slot"] = 8;
  helperBooking["durationSlots"] = 1;
  CHECK(change(matched, helperBooking, "helper", log).isEmpty())
  original = matched[0].toObject();
  CHECK(!change(matched,
                {{"op", "reschedule"},
                 {"id", 1},
                 {"date", longBook["date"]},
                 {"from", 0},
                 {"to", 1},
                 {"slot", 8},
                 {"durationSlots", 1}},
                "owner", log)
             .isEmpty())
  CHECK(matched[0].toObject() == original)

  A fragmented;
  for (int i = 0; i < 3; i++)
    fragmented.append(O{{"id", i + 1},
                        {"cart", i + 1},
                        {"date", longBook["date"]},
                        {"slot", i == 1 ? 5 : 4},
                        {"durationSlots", 1},
                        {"from", 0},
                        {"to", 1},
                        {"owner", QString("fragment-%1").arg(i)},
                        {"state", "预约"}});
  CHECK(change(fragmented, longBook, "atomic", log).isEmpty())
  CHECK(fragmented.last().toObject()["state"] == "候补")
  CHECK(fragmented.last().toObject()["cart"] == 0)

  A queue;
  O slotBook = longBook;
  slotBook["slot"] = 2;
  slotBook["durationSlots"] = 1;
  for (int i = 0; i < 3; i++) {
    slotBook["slot"] = 2;
    CHECK(change(queue, slotBook, QString("first-%1").arg(i), log).isEmpty())
  }
  for (int i = 0; i < 3; i++) {
    slotBook["slot"] = 3;
    CHECK(change(queue, slotBook, QString("next-%1").arg(i), log).isEmpty())
  }
  slotBook["slot"] = 2;
  slotBook["durationSlots"] = 2;
  CHECK(change(queue, slotBook, "long-wait", log).isEmpty())
  slotBook["durationSlots"] = 1;
  CHECK(change(queue, slotBook, "short-wait", log).isEmpty())
  CHECK(queue[6].toObject()["state"] == "候补" &&
        queue[7].toObject()["state"] == "候补")
  int logSize = log.size();
  CHECK(change(queue, {{"op", "cancel"}, {"id", 1}}, "first-0", log).isEmpty())
  CHECK(queue[6].toObject()["state"] == "候补")
  CHECK(queue[7].toObject()["state"] == "预约" &&
        queue[7].toObject()["cart"] == 1)
  CHECK(log.mid(logSize).filter("候补跳过").size() == 1)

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
  A spanning{{O{{"id", 1},
                {"cart", 1},
                {"date", "x"},
                {"slot", 0},
                {"durationSlots", 2},
                {"from", 0},
                {"to", 1},
                {"state", "预约"}},
              O{{"id", 2},
                {"cart", 1},
                {"date", "x"},
                {"slot", 2},
                {"durationSlots", 1},
                {"from", 1},
                {"to", 2},
                {"state", "预约"}}}};
  auto spanningReport = plan::solve(spanning, "x");
  CHECK(spanningReport.count == 2 && spanningReport.actual == 1 &&
        spanningReport.optimal == 1)
  CHECK(plan::solve({}, "x").best.size() == 28)
  A hand;
  auto first = b;
  first["from"] = 0;
  first["to"] = 1;
  first["slot"] = 1;
  CHECK(change(hand, first, "x", log).isEmpty())
  first["from"] = 1;
  first["to"] = 2;
  first["slot"] = 2;
  CHECK(change(hand, first, "y", log).isEmpty())
  CHECK(change(hand, {{"id", 1}, {"op", "start"}}, "x", log).isEmpty())
  CHECK(change(hand, {{"id", 1}, {"op", "finish"}}, "x", log).isEmpty())
  CHECK(change(hand, {{"id", 2}, {"op", "start"}}, "y", log).isEmpty())
  CHECK(change(hand, {{"id", 2}, {"op", "handoff"}}, "y", log).isEmpty())
  CHECK(!change(hand, {{"id", 2}, {"op", "handoff"}}, "y", log).isEmpty())
}
