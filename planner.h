#pragma once
#include "dispatch.h"
#include <algorithm>
#include <array>
namespace plan {
using Row = std::array<int, 3>;
struct Report {
  int count = 0, actual = 0, baseline = 0, optimal = 0;
  QVector<Row> best;
};
inline Report solve(A jobs, QString date) {
  Report out;
  QVector<Row> actual(20, Row{0, 0, 0});
  QHash<int, O> info;
  for (auto v : jobs) {
    auto j = v.toObject();
    if (j["date"] != date || j["state"] == "取消" || j["cart"].toInt() == 0)
      continue;
    auto id = j["id"].toInt();
    info[id] = j;
    actual[j["slot"].toInt()][j["cart"].toInt() - 1] = id;
    out.count++;
  }
  auto gain = [&](Row a, Row b) {
    int sum = 0;
    for (int i = 0; i < 3; i++)
      if (a[i] && b[i] && info.value(a[i])["to"] == info.value(b[i])["from"])
        sum++;
    return sum;
  };
  struct Path {
    int score;
    QVector<Row> rows;
  };
  QVector<Path> prev{{0, {{0, 0, 0}}}};
  Row last{};
  for (int t = 0; t < 20; t++) {
    Row r = actual[t];
    if (t)
      out.actual += gain(actual[t - 1], r);
    std::sort(r.begin(), r.end(),
              [](int a, int b) { return b == 0 ? a != 0 : a && a < b; });
    out.baseline += gain(last, r);
    last = r;
    std::sort(r.begin(), r.end());
    QVector<Path> next;
    do {
      Path best{-1, {}};
      for (const auto &p : prev) {
        int score = p.score + gain(p.rows.last(), r);
        if (score > best.score) {
          best = {score, p.rows};
          best.rows << r;
        }
      }
      next << best;
    } while (std::next_permutation(r.begin(), r.end()));
    prev = next;
  }
  for (auto p : prev)
    if (p.score > out.optimal || out.best.isEmpty()) {
      out.optimal = p.score;
      out.best = p.rows.mid(1);
    }
  return out;
}
} // namespace plan
