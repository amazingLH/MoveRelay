#pragma once
#include "dispatch.h"
#include <QtWidgets>
class Campus : public QWidget {
  struct Edge {
    int a, b, m;
    bool stairs;
  };
  QVector<Edge> edges{{0, 1, 340, false}, {0, 3, 130, true},
                      {1, 3, 230, false}, {1, 2, 220, false},
                      {3, 2, 190, false}, {2, 4, 260, false},
                      {3, 4, 150, true}};
  QVector<QPointF> nodes{
      {.12, .72}, {.33, .24}, {.66, .23}, {.56, .75}, {.88, .56}};
  QPointF point(int i) const {
    return {width() * nodes[i].x(), height() * nodes[i].y()};
  }
  bool end = false;

public:
  int a = 0, b = 1;
  bool avoid = true;
  std::function<void(int, int)> changed;
  Campus() { setMinimumHeight(240); }
  QPair<int, QList<int>> route(int from, int to) const {
    QVector<int> d(5, 100000), prev(5, -1);
    QSet<int> seen;
    d[from] = 0;
    for (int step = 0; step < 5; step++) {
      int u = -1;
      for (int i = 0; i < 5; i++)
        if (!seen.contains(i) && (u < 0 || d[i] < d[u]))
          u = i;
      seen.insert(u);
      for (auto e : edges) {
        if ((avoid && e.stairs) || (u != e.a && u != e.b))
          continue;
        int v = u == e.a ? e.b : e.a;
        if (d[u] + e.m < d[v]) {
          d[v] = d[u] + e.m;
          prev[v] = u;
        }
      }
    }
    QList<int> path;
    for (int i = to; i != -1; i = prev[i])
      path.prepend(i);
    return {d[to], path};
  }
  void mousePressEvent(QMouseEvent *e) override {
    for (int i = 0; i < 5; i++)
      if (QLineF(point(i), e->pos()).length() < 45) {
        (end ? b : a) = i;
        end = !end;
        if (changed)
          changed(a, b);
        update();
        break;
      }
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#eff7f5"));
    auto result = route(a, b);
    for (auto e : edges) {
      auto x = point(e.a), y = point(e.b);
      int i = result.second.indexOf(e.a), j = result.second.indexOf(e.b);
      bool hit = i >= 0 && j >= 0 && qAbs(i - j) == 1;
      p.setPen(QPen(QColor(hit ? "#2065da" : "#bbcbd4"), hit ? 5 : 3,
                    e.stairs ? Qt::DashLine : Qt::SolidLine));
      p.drawLine(x, y);
      p.setPen(QColor("#213457"));
      p.drawText((x + y) / 2 + QPointF(2, -6), QString::number(e.m) + " m");
    }
    for (int i = 0; i < 5; i++) {
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(i == a ? "#087a64" : i == b ? "#2755c5" : "#48617a"));
      p.drawRoundedRect(QRectF(point(i) - QPointF(48, 16), QSizeF(96, 32)), 12,
                        12);
      p.setPen(Qt::white);
      p.drawText(QRectF(point(i) - QPointF(48, 16), QSizeF(96, 32)),
                 Qt::AlignCenter, places()[i]);
    }
    p.setPen(QColor("#224477"));
    p.drawText(
        18, height() - 14,
        QString("模拟距离 %1 米    ·    虚线为台阶    ·    下一次点击选择%2")
            .arg(result.first)
            .arg(end ? "终点" : "起点"));
  }
};