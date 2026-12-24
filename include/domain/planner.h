#pragma once
#include "domain/dispatch.h"
#include <algorithm>
#include <array>
namespace plan {
using Row = std::array<int, 3>;
struct Report {
  int count = 0, actual = 0, baseline = 0, optimal = 0;
  bool baselineFeasible = true;
  QVector<Row> best;
};
inline Report solve(A jobs, QString date) {
  Report out;
  QVector<Row> actual(daySlots, Row{0, 0, 0});
  QVector<QVector<int>> starting(daySlots);
  QHash<int, O> info;
  for (auto v : jobs) {
    auto j = v.toObject();
    int cart = j["cart"].toInt(), slot = j["slot"].toInt();
    if (j["date"] != date || j["state"] == "取消" || cart < 1 || cart > 3 ||
        slot < 0 || slot + slotCount(j) > daySlots)
      continue;
    auto id = j["id"].toInt();
    info[id] = j;
    starting[slot] << id;
    for (int t = slot; t < endSlot(j); t++)
      actual[t][cart - 1] = id;
    out.count++;
  }
  auto gain = [&](int previous, int current) {
    if (!previous || !current || previous == current)
      return 0;
    auto a = info.value(previous), b = info.value(current);
    return endSlot(a) == b["slot"].toInt() && a["to"] == b["from"] ? 1 : 0;
  };
  for (int t = 1; t < daySlots; t++)
    for (int cart = 0; cart < 3; cart++)
      out.actual += gain(actual[t - 1][cart], actual[t][cart]);

  Row baseline{};
  for (int t = 0; t < daySlots && out.baselineFeasible; t++) {
    Row current = baseline;
    for (int cart = 0; cart < 3; cart++)
      if (current[cart] && endSlot(info[current[cart]]) <= t)
        current[cart] = 0;
    auto ids = starting[t];
    std::sort(ids.begin(), ids.end());
    for (int id : ids) {
      auto free = std::find(current.begin(), current.end(), 0);
      if (free == current.end()) {
        out.baselineFeasible = false;
        break;
      }
      int cart = int(free - current.begin());
      current[cart] = id;
      out.baseline += gain(baseline[cart], id);
    }
    baseline = current;
  }

  struct Path {
    int score;
    QVector<Row> rows;
  };
  QVector<Path> previous{{0, {}}};
  for (int t = 0; t < daySlots; t++) {
    auto ids = starting[t];
    std::sort(ids.begin(), ids.end());
    QVector<Path> next;
    for (const auto &path : previous) {
      std::sort(ids.begin(), ids.end());
      Row before = path.rows.isEmpty() ? Row{0, 0, 0} : path.rows.last();
      Row base = before;
      QVector<int> free;
      for (int cart = 0; cart < 3; cart++) {
        if (base[cart] && endSlot(info[base[cart]]) <= t)
          base[cart] = 0;
        if (!base[cart])
          free << cart;
      }
      if (free.size() < ids.size())
        continue;
      do {
        Row candidate = base;
        int score = path.score;
        for (int i = 0; i < ids.size(); i++) {
          candidate[free[i]] = ids[i];
          score += gain(before[free[i]], ids[i]);
        }
        bool found = false;
        for (auto &other : next)
          if (other.rows.last() == candidate) {
            found = true;
            if (score > other.score) {
              other.score = score;
              other.rows = path.rows;
              other.rows << candidate;
            }
            break;
          }
        if (!found) {
          auto rows = path.rows;
          rows << candidate;
          next << Path{score, rows};
        }
      } while (std::next_permutation(ids.begin(), ids.end()));
    }
    previous = next;
  }
  for (const auto &path : previous)
    if (path.score > out.optimal || out.best.isEmpty()) {
      out.optimal = path.score;
      out.best = path.rows;
    }
  return out;
}
} // namespace plan
