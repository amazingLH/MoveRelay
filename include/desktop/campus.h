#pragma once
#include "domain/dispatch.h"
#include <QtWidgets>
#include <cmath>
#include <limits>

// Junctions traced from the 2020 Hunnan orientation plan. Coordinates are
// normalized drawing units, not surveyed positions. Only roads are routable.
class Campus : public QWidget {
  QVector<QPoint> nodes;
  QVector<QPair<int, int>> roads;
  QHash<int, int> entrance;
  QHash<int, QPoint> centers;
  int junction(QPoint pt) {
    int i = nodes.indexOf(pt);
    if (i >= 0)
      return i;
    nodes << pt;
    return nodes.size() - 1;
  }
  void road(std::initializer_list<QPoint> parts) {
    int prev = -1;
    for (auto pt : parts) {
      int next = junction(pt);
      if (prev >= 0)
        roads.append(qMakePair(prev, next));
      prev = next;
    }
  }
  void place(int id, QPoint center, QPoint access) {
    centers.insert(id, center);
    entrance.insert(id, junction(access));
  }
  QPointF screen(QPoint pt) const {
    return {36 + pt.x() * (width() - 72) / 1000.,
            (height() - 8) * pt.y() / 1000.};
  }
  bool compact() const { return height() < 360 || width() < 850; }
  double scale() const { return qBound(.60, (height() - 8) / 465., 1.55); }
  QRectF hit(int id) const {
    QPointF c = screen(centers.value(id));
    return {c.x() - 39, c.y() - 15 * scale() - 7, 78, 30 * scale() + 19};
  }

public:
  int a = 0, b = 13, pickup = -1;
  bool blank = false;
  bool choosingEnd() const { return b < 0; }
  bool ready() const {
    return !blank && !choosingEnd() && a != b && !route(a, b).second.isEmpty();
  }
  std::function<void(int)> picked;
  QPointF stationCenter(int id) const { return screen(centers.value(id)); }
  Campus() {
    setMinimumSize(730, 266);
    setCursor(Qt::PointingHandCursor);
    road({{75, 175},
          {150, 175},
          {245, 175},
          {320, 175},
          {410, 175},
          {430, 200},
          {460, 205},
          {520, 205},
          {570, 205},
          {610, 175},
          {835, 175}});
    road({{520, 65}, {520, 205}});
    road({{0, 380}, {75, 380}, {245, 380}, {330, 380}, {365, 380}, {430, 380}});
    road({{610, 380}, {725, 380}, {755, 380}, {835, 380}, {1000, 380}});
    road({{75, 600},
          {150, 600},
          {245, 600},
          {310, 600},
          {375, 600},
          {430, 600},
          {520, 600},
          {610, 600},
          {685, 600},
          {835, 600}});
    road({{0, 760}, {150, 760}, {190, 760}, {310, 760}, {375, 760}});
    road({{685, 760}, {765, 760}, {835, 760}});
    road({{75, 910},
          {150, 910},
          {310, 910},
          {375, 910},
          {630, 910},
          {765, 910},
          {835, 910}});
    road({{75, 175}, {75, 380}, {75, 555}});
    road({{245, 175}, {245, 380}, {245, 600}});
    road({{430, 200}, {430, 380}, {430, 600}});
    road({{610, 175}, {610, 380}, {610, 600}});
    road({{835, 175}, {835, 380}, {835, 600}, {835, 760}, {835, 910}});
    road({{375, 600}, {375, 760}, {375, 910}});
    road({{685, 600}, {685, 760}, {685, 855}, {630, 910}, {630, 980}});
    place(0, {630, 920}, {630, 980});
    place(4, {520, 78}, {520, 65});
    place(5, {995, 380}, {1000, 380});
    place(6, {5, 380}, {0, 380});
    place(7, {5, 760}, {0, 760});
    place(8, {250, 78}, {245, 175});
    place(9, {155, 268}, {150, 175});
    place(10, {155, 485}, {150, 600});
    place(11, {330, 268}, {330, 380});
    place(12, {330, 485}, {365, 380});
    place(13, {520, 340}, {430, 380});
    place(14, {725, 268}, {725, 380});
    place(15, {725, 485}, {755, 380});
    place(16, {520, 513}, {520, 600});
    place(17, {295, 671}, {310, 600});
    place(18, {578, 690}, {685, 600});
    place(19, {295, 829}, {310, 760});
    place(20, {150, 829}, {150, 760});
    place(21, {150, 671}, {190, 760});
    place(22, {765, 829}, {765, 760});
    place(23, {765, 671}, {835, 760});
  }
  QPair<int, QList<int>> route(int from, int to) const {
    if (!entrance.contains(from) || !entrance.contains(to))
      return {100000, {}};
    int start = entrance[from], goal = entrance[to];
    QVector<int> d(nodes.size(), 100000), prev(nodes.size(), -1);
    QSet<int> seen;
    d[start] = 0;
    while (true) {
      int u = -1;
      for (int i = 0; i < nodes.size(); ++i)
        if (!seen.contains(i) && d[i] < 100000 && (u < 0 || d[i] < d[u]))
          u = i;
      if (u < 0 || u == goal)
        break;
      seen.insert(u);
      for (auto e : roads) {
        if (e.first != u && e.second != u)
          continue;
        int v = e.first == u ? e.second : e.first;
        auto delta = nodes[v] - nodes[u];
        int cost = qRound(std::hypot(.82 * delta.x(), 1.1 * delta.y()));
        if (d[u] + cost < d[v]) {
          d[v] = d[u] + cost;
          prev[v] = u;
        }
      }
    }
    QList<int> path;
    if (d[goal] < 100000)
      for (int i = goal; i != -1; i = prev[i])
        path.prepend(i);
    return {d[goal], path};
  }
  void mousePressEvent(QMouseEvent *e) override {
    if (blank || e->button() != Qt::LeftButton)
      return;
    int nearest = -1;
    double distance = std::numeric_limits<double>::max();
    for (int i : centers.keys()) {
      if (!hit(i).contains(e->pos()))
        continue;
      double d = QLineF(stationCenter(i), e->pos()).length();
      if (d < distance) {
        nearest = i;
        distance = d;
      }
    }
    if (nearest >= 0 && picked)
      picked(nearest);
  }
  void icon(QPainter &p, int id) const {
    p.save();
    auto center = screen(centers[id]);
    p.translate(center - QPointF(0, 8));
    p.scale(scale(), scale());
    auto box = [&](int x, int y, int w, int h, QColor c, int radius = 1) {
      p.setPen(Qt::NoPen);
      p.setBrush(c);
      p.drawRoundedRect(QRectF(x, y, w, h), radius, radius);
    };
    auto line = [&](int x, int y, int x2, int y2, QColor c, int w = 2) {
      p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap));
      p.drawLine(x, y, x2, y2);
    };
    QColor ink("#21446b"), sky("#93dbf3"), white("#fffdf4"), teal("#208978"),
        coral("#cc674a");
    box(-23, 11, 46, 5, QColor(15, 58, 70, 40), 3);
    if (id <= 7) {
      for (int x : {-18, 12}) {
        box(x, -9, 6, 22, ink);
        box(x - 2, 9, 10, 4, teal);
      }
      box(-23, -12, 46, 7, teal, 2);
      box(-9, -14, 18, 10, ink, 2);
      for (int i = -1; i < 2; ++i)
        box(i * 5 - 1, -10, 3, 3, white);
      line(-8, 12, 8, 12, ink);
    } else if (id == 13 || id == 12) {
      box(-19, -6, 38, 17, white);
      box(-21, 9, 42, 4, ink);
      box(-18, 6, 36, 3, sky);
      for (int x = -15; x <= 15; x += 10)
        box(x - 2, -6, 4, 14, ink);
      p.setBrush(id == 13 ? ink : coral);
      p.drawPolygon(
          QPolygonF({QPointF(-24, -5), QPointF(0, -17), QPointF(24, -5)}));
      box(-3, -12, 6, 6, white, 3);
    } else if (id == 9 || id == 10) {
      box(-24, -14, 48, 28, id == 9 ? coral : QColor("#39a586"),
          id == 9 ? 3 : 14);
      p.setPen(QPen(white, 1.4));
      p.setBrush(Qt::NoBrush);
      p.drawRoundedRect(QRectF(-20, -10, 40, 20), id == 9 ? 1 : 10,
                        id == 9 ? 1 : 10);
      p.drawEllipse(QPointF(0, 0), 5, 5);
      line(0, -10, 0, 10, white, 1);
    } else if (id == 16) {
      for (int j = 0; j < 3; j++)
        box(-19 + 4 * j, 9 - 5 * j, 38 - j * 8, 4, teal);
      box(-5, -15, 10, 14, ink);
      box(-3, -14, 6, 7, sky);
    } else if (id == 17) {
      box(-17, -8, 34, 21, white);
      box(-6, 1, 12, 12, ink);
      for (int j = -3; j <= 3; j++)
        box(6 * j - 3, -12, 6, 11, j % 2 ? coral : QColor("#ffbd5a"), 2);
      box(-21, -15, 42, 4, coral);
    } else {
      QColor roof = id >= 19 ? coral : id == 15 ? teal : ink;
      int w = id == 18 || id == 8 ? 24 : 19;
      box(-w, -10, 2 * w, 23, white, 2);
      box(-w, -13, 2 * w, 5, roof, 2);
      box(w - 6, -8, 6, 21, QColor("#bdd1dc"));
      box(-4, 4, 8, 9, roof);
      for (int j = -2; j <= 2; j++)
        for (int k = 0; k < 2; k++)
          if (!k || j)
            box(7 * j - 2, k * 8 - 5, 4, 5, id >= 19 ? ink : teal);
      if (id == 11 || id == 14 || id == 8)
        box(-9, -16, 18, 10, roof, 2);
      if (id == 14)
        box(-6, -14, 12, 6, sky);
    }
    p.restore();
  }
  void paintEvent(QPaintEvent *) override {
    if (blank)
      return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()), 14, 14);
    p.setClipPath(shape);
    p.fillRect(rect(), QColor("#e3f2e9"));
    p.setPen(Qt::NoPen);
    for (auto c : centers) {
      QPointF mid = screen(c);
      p.setBrush(QColor("#d2e9db"));
      p.drawRoundedRect(QRectF(mid - QPointF(44, 19), QSizeF(88, 38)), 12, 12);
    }
    for (int x : {40, 890, 950})
      for (int y = 85; y < 975; y += 96) {
        if ((y > 290 && y < 480) || (y > 680 && y < 840))
          continue;
        auto pt = screen({x, y});
        p.setBrush(QColor("#b4dfc3"));
        p.drawEllipse(pt, 6., 6.);
        p.setBrush(QColor("#84cba4"));
        p.drawEllipse(pt - QPointF(1, 2), 4., 4.);
      }
    p.setPen(QPen(QColor("#93d6e6"), 9, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(screen({470, 600}), screen({455, 955}));
    p.setBrush(QColor("#93d6e6"));
    p.drawEllipse(screen({456, 969}), width() * .053, height() * .053);
    for (int pass = 0; pass < 3; ++pass) {
      p.setPen(QPen(QColor(pass == 0   ? "#bdcfd2"
                           : pass == 1 ? "#ffffff"
                                       : "#b7c8cd"),
                    pass == 0   ? 13
                    : pass == 1 ? 10
                                : 1,
                    pass == 2 ? Qt::DashLine : Qt::SolidLine, Qt::RoundCap));
      for (auto e : roads)
        p.drawLine(screen(nodes[e.first]), screen(nodes[e.second]));
    }
    const bool end = choosingEnd();
    auto result = route(a, b);
    if (!end && !result.second.empty()) {
      QPolygonF path;
      for (int v : result.second)
        path << screen(nodes[v]);
      p.setPen(QPen(QColor("#2463df"), 6, Qt::SolidLine, Qt::RoundCap,
                    Qt::RoundJoin));
      p.setBrush(Qt::NoBrush);
      p.drawPolyline(path);
      for (int id : {a, b}) {
        QPointF access = screen(nodes[entrance[id]]);
        p.setPen(QPen(QColor(id == a ? "#007d67" : "#225bce"), 2, Qt::DotLine));
        p.drawLine(screen(centers[id]), access);
        p.setBrush(Qt::white);
        p.setPen(QPen(QColor("#2463df"), 3));
        p.drawEllipse(access, 5., 5.);
      }
    }
    auto f = font();
    f.setPixelSize(compact() ? 11 : height() > 620 ? 15 : 13);
    f.setBold(true);
    p.setFont(f);
    for (int id : centers.keys()) {
      icon(p, id);
      bool selected = id == a || (!end && id == b);
      QString name = (id == a           ? QString("起 · ")
                      : !end && id == b ? QString("终 · ")
                                        : QString()) +
                     places()[id];
      if (id == pickup) name += "（取车地）";
      int w = p.fontMetrics().horizontalAdvance(name) + 12,
          h = p.fontMetrics().height() + 3;
      auto c = screen(centers[id]);
      QRectF r(qBound(2, int(c.x()) - w / 2, qMax(2, width() - w - 2)), c.y() + 14 * scale() - 7, w, h);
      p.setPen(Qt::NoPen);
      p.setBrush(selected ? QColor(id == a ? "#047d70" : "#215bd3")
                          : id == pickup ? QColor("#ffe3a1") : QColor(255, 255, 255, 235));
      p.drawRoundedRect(r, 6, 6);
      p.setPen(selected ? Qt::white : QColor("#153451"));
      p.drawText(r, Qt::AlignCenter, name);
    }
    f.setBold(false);
    f.setPixelSize(12);
    p.setFont(f);
    p.setPen(QColor("#315173"));
    p.drawText(rect().adjusted(12, 0, -12, -4),
               Qt::AlignRight | Qt::AlignBottom, "示意路网 · 距离为估算值");

  }
};
