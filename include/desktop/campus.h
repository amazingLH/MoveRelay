#pragma once
#include "domain/dispatch.h"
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
    if (width() < 540) {
      static const QPointF miniNodes[] = {
          {.135, .73}, {.28, .18}, {.72, .18}, {.51, .73}, {.865, .54}};
      return {width() * miniNodes[i].x(), height() * miniNodes[i].y()};
    }
    return {width() * nodes[i].x(), height() * nodes[i].y()};
  }
  bool end = false;

public:
  int a = 0, b = 1;
  bool avoid = true;
  std::function<void(int, int)> changed;
  Campus() {
    setCursor(Qt::PointingHandCursor);
    setMinimumHeight(215);
  }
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
    const bool compact = width() < 540;
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()), 14, 14);
    p.setClipPath(shape);
    p.fillRect(rect(), QColor("#edf5f5"));
    p.setPen(QPen(QColor("#d6e7e8"), 2));
    for (int x = 0; x < width(); x += 22)
      for (int y = 0; y < height(); y += 22)
        p.drawPoint(x, y);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#ffffff"), 14, Qt::SolidLine, Qt::RoundCap));
    for (auto e : edges)
      p.drawLine(point(e.a), point(e.b));
    auto result = route(a, b);
    for (auto e : edges) {
      auto x = point(e.a), y = point(e.b);
      int i = result.second.indexOf(e.a), j = result.second.indexOf(e.b);
      bool hit = i >= 0 && j >= 0 && qAbs(i - j) == 1;
      p.setPen(QPen(QColor(hit ? "#2765dd" : "#a6bacd"), hit ? 5 : 2.5,
                    e.stairs ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
      p.drawLine(x, y);
      auto mid = (x + y) / 2;
      QRectF tag(mid - QPointF(compact ? 23 : 29, 11),
                 QSizeF(compact ? 46 : 58, 22));
      p.setPen(Qt::NoPen);
      p.setBrush(hit ? QColor("#dce8ff") : QColor("#ffffff"));
      p.drawRoundedRect(tag, 10, 10);
      p.setPen(QColor(hit ? "#1546ae" : "#576c81"));
      auto f = font();
      f.setPixelSize(compact ? 12 : 13);
      f.setBold(hit);
      p.setFont(f);
      p.drawText(tag, Qt::AlignCenter, QString::number(e.m) + " m");
    }
    for (int i = 0; i < 5; i++) {
      bool chosen = i == a || i == b;
      auto center = point(i);
      QRectF label(center - QPointF(compact ? 39 : 52, 18),
                   QSizeF(compact ? 78 : 104, 36));
      p.setPen(Qt::NoPen);
      p.setBrush(QColor(31, 60, 94, 22));
      p.drawRoundedRect(label.translated(0, 3), 18, 18);
      p.setBrush(QColor(i == a ? "#007f71" : i == b ? "#225bce" : "#ffffff"));
      p.drawRoundedRect(label, 18, 18);
      auto f = font();
      f.setPixelSize(compact ? 12 : 14);
      f.setBold(true);
      p.setFont(f);
      p.setPen(chosen ? Qt::white : QColor("#344e6a"));
      p.drawText(label, Qt::AlignCenter,
                 (i == a   ? QString("起 · ")
                  : i == b ? QString("终 · ")
                           : QString()) +
                     places()[i]);
    }
    auto f = font();
    f.setPixelSize(compact ? 12 : 13);
    p.setFont(f);
    p.setPen(QColor("#415b74"));
    p.drawText(
        16, height() - 14,
        QString("示意路线 %1 米    ·    虚线为台阶    ·    点击站点选择%2")
            .arg(result.first)
            .arg(end ? "终点" : "起点"));
  }
};
