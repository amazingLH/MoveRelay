#pragma once
#include "domain/dispatch.h"
#include <QtWidgets>
namespace ux {
class Metric : public QFrame {
public:
  std::function<void()> activate;
  Metric() {
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
  }
  void mouseReleaseEvent(QMouseEvent *e) override {
    if (e->button() == Qt::LeftButton && rect().contains(e->pos()) && activate)
      activate();
  }
  void keyPressEvent(QKeyEvent *e) override {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Space) && activate)
      activate();
    else
      QFrame::keyPressEvent(e);
  }
};
inline void feedbackOnPress(QPushButton *p) {
  p->setCursor(Qt::PointingHandCursor);
  QObject::connect(p, &QPushButton::pressed, p, [p] {
    auto fade = new QGraphicsOpacityEffect(p);
    p->setGraphicsEffect(fade);
    auto a = new QPropertyAnimation(fade, "opacity", fade);
    a->setDuration(175);
    a->setStartValue(.58);
    a->setEndValue(1.);
    a->start(QAbstractAnimation::DeleteWhenStopped);
  });
}

class Style final : public QProxyStyle {
public:
  Style() : QProxyStyle("Fusion") {}
  void drawPrimitive(PrimitiveElement element, const QStyleOption *opt,
                     QPainter *p, const QWidget *w = nullptr) const override {
    if (element == PE_FrameFocusRect && w &&
        (qobject_cast<const QAbstractButton *>(w) ||
         qobject_cast<const QAbstractItemView *>(w) ||
         qobject_cast<const QComboBox *>(w)))
      return;
    QProxyStyle::drawPrimitive(element, opt, p, w);
  }
};
inline void toast(QWidget *parent, QString text, bool error = false) {
  auto host = parent->window();
  if (auto last = host->findChild<QLabel *>("toast")) {
    last->hide();
    last->setObjectName("");
    last->deleteLater();
  }
  auto label = new QLabel(host);
  label->setObjectName("toast");
  label->setTextFormat(Qt::PlainText);
  label->setText(text);
  label->setWordWrap(false);
  label->setAttribute(Qt::WA_TransparentForMouseEvents);
  label->setStyleSheet(QString("color:white;background:%1;border:none;border-"
                               "radius:10px;padding:13px 24px;font-size:17px;font-weight:600;")
                           .arg(error ? "#a53446" : "#143759"));
  // Measure the styled, unwrapped label including padding before deciding to wrap.
  label->ensurePolished();
  const int limit = qMax(1, host->width() - 36);
  const auto natural = label->sizeHint() + QSize(6, 0);
  if (natural.width() <= limit) {
    label->resize(natural);
  } else {
    label->setWordWrap(true);
    int width = limit;
    const int height = label->heightForWidth(width);
    // Balance Chinese lines without adding an extra line.
    for (int w = limit - 12; w >= limit / 2 && w > 80; w -= 12) {
      if (label->heightForWidth(w) > height)
        break;
      width = w;
    }
    label->resize(width, height);
  }
  label->move((host->width() - label->width()) / 2, 18);
  auto opacity = new QGraphicsOpacityEffect(label);
  label->setGraphicsEffect(opacity);
  auto anim = new QPropertyAnimation(opacity, "opacity", label);
  anim->setDuration(error ? 4400 : 2600);
  anim->setKeyValueAt(0, 0.);
  anim->setKeyValueAt(.06, 1.);
  anim->setKeyValueAt(.88, 1.);
  anim->setEndValue(0.);
  QObject::connect(anim, &QPropertyAnimation::finished, label,
                   &QWidget::deleteLater);
  label->show();
  label->raise();
  anim->start();
}
inline QString hint(O j) {
  auto state = j["state"].toString();
  if (state == "候补")
    return j["position"].toInt()
               ? QString("排在第 %1 位，前方释放完整时段后自动递补")
                     .arg(j["position"].toInt())
               : "打开详情查看排位，取消即可退出候补";
  if (state == "待确认")
    return "已轮到你，请在详情所示截止前确认补位";
  if (j["verified"].toBool())
    return "原地交接已核实";
  if (j["helping"].toBool())
    return "已加入助搬，取车前可退出";
  if (state == "搬运中")
    return "上一单同车在此地归还时可核实交接，否则直接归还";
  if (state == "预约" && j["matched"].toBool())
    return "已有同学接单，取车前可由对方退出";
  if (state == "预约" && j["need"].toBool())
    return "等待同学接单，撤销助搬仍保留车辆";
  return state == "预约" ? "可发布助搬请求，或按时取车" : "查看订单记录";
}
inline void polish(QWidget *root) {
  for (auto b : root->findChildren<QPushButton *>()) {
    feedbackOnPress(b);
    b->setAutoDefault(false);
    b->setMinimumHeight(34);
  }
}
} // namespace ux