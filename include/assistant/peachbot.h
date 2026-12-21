#pragma once
#include <QtWidgets>

// Overlay on the signed-in workspace. A layout spacer anchors the initial
// position.
class PeachBot final : public QAbstractButton {
  QWidget *dock;
  QPointer<QFrame> menu;
  QPropertyAnimation reveal;
  QVariantAnimation idle;
  QPoint origin, offset;
  bool dragging = false, placed = false;
  QPoint bounded(QPoint p, QSize s) const {
    return {qBound(0, p.x(), qMax(0, parentWidget()->width() - s.width())),
            qBound(0, p.y(), qMax(0, parentWidget()->height() - s.height()))};
  }
  void arrange() {
    QPoint target = placed
                        ? pos()
                        : dock->mapTo(parentWidget(), dock->rect().center()) -
                              rect().center();
    move(bounded(target, size()));
    raise();
  }
  void toggleMenu() {
    if (menu->isVisible()) {
      menu->hide();
      return;
    }
    menu->adjustSize();
    int x = geometry().right() + 6;
    if (x + menu->width() > parentWidget()->width())
      x = this->x() - menu->width() - 6;
    auto end =
        bounded({x, y() + (height() - menu->height()) / 2}, menu->size());
    reveal.stop();
    reveal.setStartValue(bounded(end + QPoint(0, 10), menu->size()));
    reveal.setEndValue(end);
    menu->show();
    menu->raise();
    reveal.start();
    menu->findChild<QPushButton *>()->setFocus();
  }

public:
  explicit PeachBot(QWidget *area, QBoxLayout *nav)
      : QAbstractButton(area), dock(new QWidget), menu(new QFrame(area)),
        reveal(menu, "pos") {
    setObjectName("peach");
    setAccessibleName("桃桃助手");
    setToolTip("桃桃助手 · 单击打开，按住左键拖动");
    setCursor(Qt::PointingHandCursor);
    setFixedSize(106, 106);
    setFocusPolicy(Qt::StrongFocus);
    dock->setFixedHeight(102);
    nav->addWidget(dock);
    dock->installEventFilter(this);
    area->installEventFilter(this);
    menu->setObjectName("peachActions");
    menu->setStyleSheet(
        "QFrame#peachActions{background:white;border:1px solid "
        "#f3b8d3;border-radius:14px;}"
        "QPushButton{background:white;color:#813552;border:0;border-radius:8px;"
        "padding:7px 21px;}"
        "QPushButton:hover,QPushButton:focus{background:#ffe8f3;}"
        "QPushButton#talk{background:#cb3877;color:white;font-weight:bold;}"
        "QPushButton#talk:hover{background:#ac2461;}");
    auto col = new QVBoxLayout(menu);
    col->setContentsMargins(7, 7, 7, 7);
    col->setSpacing(3);
    auto talk = new QPushButton("开始对话");
    talk->setObjectName("talk");
    auto cancel = new QPushButton("取消");
    for (auto b : {talk, cancel}) {
      col->addWidget(b);
      b->setCursor(Qt::PointingHandCursor);
    }
    menu->hide();
    menu->installEventFilter(this);
    reveal.setDuration(180);
    reveal.setEasingCurve(QEasingCurve::OutCubic);
    connect(talk, &QPushButton::clicked, this, [this] {
      menu->hide();
      emit clicked();
    });
    connect(cancel, &QPushButton::clicked, this, [this] {
      menu->hide();
      setFocus();
    });
    idle.setStartValue(0.);
    idle.setEndValue(1.);
    idle.setDuration(3600);
    idle.setLoopCount(-1);
    connect(&idle, &QVariantAnimation::valueChanged, this,
            [this] { update(); });
  }

protected:
  bool eventFilter(QObject *obj, QEvent *e) override {
    if (!menu)
      return false;
    if (obj == menu.data()) {
      if (e->type() == QEvent::Show)
        qApp->installEventFilter(this);
      if (e->type() == QEvent::Hide)
        qApp->removeEventFilter(this);
    }
    if ((obj == dock || obj == parentWidget()) &&
        (e->type() == QEvent::Resize || e->type() == QEvent::Move)) {
      if (isVisible()) {
        menu->hide();
        arrange();
      }
    }
    if (menu->isVisible()) {
      if (e->type() == QEvent::KeyPress &&
          static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        menu->hide();
        setFocus();
        return true;
      }
      if (e->type() == QEvent::MouseButtonPress) {
        auto pt = static_cast<QMouseEvent *>(e)->globalPos();
        if (!menu->rect().contains(menu->mapFromGlobal(pt)) &&
            !rect().contains(mapFromGlobal(pt)))
          menu->hide();
      }
      if (e->type() == QEvent::ApplicationDeactivate)
        menu->hide();
    }
    return false;
  }
  void showEvent(QShowEvent *) override {
    arrange();
    if (!qEnvironmentVariableIsSet("MR_REDUCED_MOTION"))
      idle.start();
  }
  void hideEvent(QHideEvent *) override {
    idle.stop();
    if (menu)
      menu->hide();
    dragging = false;
    setDown(false);
    setCursor(Qt::PointingHandCursor);
  }
  void mousePressEvent(QMouseEvent *e) override {
    if (e->button() != Qt::LeftButton) {
      e->ignore();
      return;
    }
    origin = e->globalPos();
    offset = e->pos();
    dragging = false;
    setDown(true);
    raise();
  }
  void mouseMoveEvent(QMouseEvent *e) override {
    if (!isDown() || !(e->buttons() & Qt::LeftButton))
      return;
    if (!dragging && (e->globalPos() - origin).manhattanLength() <
                         QApplication::startDragDistance())
      return;
    menu->hide();
    dragging = placed = true;
    setCursor(Qt::ClosedHandCursor);
    move(bounded(parentWidget()->mapFromGlobal(e->globalPos()) - offset,
                 size()));
    update();
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    if (e->button() != Qt::LeftButton || !isDown())
      return;
    setDown(false);
    setCursor(Qt::PointingHandCursor);
    if (dragging || (e->globalPos() - origin).manhattanLength() >=
                        QApplication::startDragDistance()) {
      placed = true;
      move(bounded(parentWidget()->mapFromGlobal(e->globalPos()) - offset,
                   size()));
    } else
      toggleMenu();
    dragging = false;
    update();
  }
  void keyPressEvent(QKeyEvent *e) override {
    if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Return) {
      if (!e->isAutoRepeat())
        toggleMenu();
      return;
    }
    QWidget::keyPressEvent(e);
  }
  void keyReleaseEvent(QKeyEvent *e) override { QWidget::keyReleaseEvent(e); }
  void paintEvent(QPaintEvent *) override {
    const double t = idle.currentValue().toDouble(), wave = qSin(t * 6.283185);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(width()/2., height()/2.);
    p.scale(.99, .99);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(130, 38, 86, 60));
    p.drawEllipse(QPointF(0, 45), 21 + 3 * wave, 3.);
    p.translate(0, dragging ? -2 : wave * 2.8);
    p.rotate(dragging ? -10 : wave * 2);
    if (isDown())
      p.scale(.94, .94);
    auto pill = [&](QRectF r, double radius, QColor color) {
      p.setPen(Qt::NoPen);
      p.setBrush(color);
      p.drawRoundedRect(r, radius, radius);
    };
    auto line = [&](QColor c, double w) {
      p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap));
      p.setBrush(Qt::NoBrush);
    };
    QColor pink("#ff70ad"), white("#fff8fd");
    for (int side : {-1, 1}) {
      pill({side * 12. - 8, 29, 16, 12}, 6, pink);
      p.save();
      p.translate(side * 20, 17);
      p.rotate(side * (underMouse() || dragging ? -128 + 16 * qSin(t * 25)
                                                : -36 + 8 * wave));
      pill({-7, -2, 14, 20}, 7, white);
      pill({-6, 5, 12, 13}, 6, pink);
      p.restore();
    }
    pill({-23, 7, 46, 30}, 14, white);
    pill({-20, 9, 40, 25}, 12, QColor("#ff96c4"));
    QPainterPath heart;
    heart.moveTo(0, 31);
    heart.cubicTo(-18, 20, -5, 15, 0, 21);
    heart.cubicTo(5, 15, 18, 20, 0, 31);
    p.fillPath(heart, white);
    pill({-42, -17, 84, 22}, 10, pink);
    QLinearGradient shell(0, -37, 0, 17);
    shell.setColorAt(0, QColor("#ffdaea"));
    shell.setColorAt(1, QColor("#ff72ae"));
    p.setBrush(shell);
    p.setPen(QPen(white, 2.8));
    p.drawRoundedRect(QRectF(-36, -36, 72, 53), 24, 24);
    pill({-29, -25, 58, 34}, 16, QColor("#45234e"));
    double blink = qBound(0., qAbs(t - .63) * 30., 1.);
    for (int side : {-1, 1}) {
      line(white, 5);
      p.drawLine(QPointF(side * 13, -10 - 3 * blink),
                 QPointF(side * 13, -10 + 3 * blink));
      pill({side * 20. - 4, -5, 8, 4}, 2, QColor("#ff90c0"));
    }
    line(white, 2.5);
    QPainterPath smile;
    smile.moveTo(-4, -5);
    smile.quadTo(0, 1, 4, -5);
    p.drawPath(smile);
    p.translate(0, -34);
    p.rotate(6 * wave);
    QPainterPath leaf;
    leaf.cubicTo(1, -12, 12, -13, 19, -12);
    leaf.cubicTo(15, -3, 10, 1, 0, 0);
    p.fillPath(leaf, QColor("#68e2b9"));
    p.scale(-.8, .8);
    p.fillPath(leaf, QColor("#25ba9d"));
  }
};
