#pragma once
#include <QtWidgets>
namespace ui {
// A parcel riding a handcart. Coordinates are in a 100-unit square.
class RelayMark final : public QWidget {
  QVariantAnimation motion;
  bool onDark;

public:
  explicit RelayMark(bool dark, QWidget *parent = nullptr)
      : QWidget(parent), onDark(dark) {
    setAccessibleName("搬搭子");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    motion.setDuration(4200);
    motion.setStartValue(0.);
    motion.setEndValue(1.);
    motion.setLoopCount(-1);
    connect(&motion, &QVariantAnimation::valueChanged, this,
            [this] { update(); });
  }

protected:
  void showEvent(QShowEvent *event) override {
    QWidget::showEvent(event);
    if (!qEnvironmentVariableIsSet("MR_REDUCED_MOTION"))
      motion.start();
  }
  void hideEvent(QHideEvent *event) override {
    motion.stop();
    QWidget::hideEvent(event);
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal unit = qMin(width(), height()) / 100.;
    p.scale(unit, unit);
    const double t = motion.currentValue().toDouble();
    const double angle = 6.283185307 * t;
    const double roll = qSin(angle);
    const double bump = qPow(qMax(0., qSin(2 * angle)), 6.);
    const QColor frame = onDark ? QColor("#f2fbff") : QColor("#2046aa");
    const QColor ink("#102e55");
    const QColor gold("#ffbe4c");
    auto stroke = [&](QColor c, double w) {
      p.setPen(QPen(c, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.setBrush(Qt::NoBrush);
    };
    p.translate(3 * roll, -1.3 * bump);
    // Short strokes trace the parcel's movement.
    stroke(onDark ? QColor("#67e5d1") : QColor("#188fa3"), 4);
    p.drawLine(QPointF(6, 46), QPointF(15 + 3 * roll, 46));
    p.drawLine(QPointF(11, 56), QPointF(20 + 2 * roll, 56));
    p.save();
    p.translate(57, 60 - 4 * bump);
    p.rotate(3 * roll);
    QLinearGradient mint(-23, -42, 21, 0);
    mint.setColorAt(0, onDark ? QColor("#a3ffdb") : QColor("#48e1ba"));
    mint.setColorAt(1, onDark ? QColor("#33d8c7") : QColor("#17c2bc"));
    p.setPen(Qt::NoPen);
    p.setBrush(mint);
    p.drawRoundedRect(QRectF(-25, -41, 50, 41), 9, 9);
    p.setBrush(gold);
    QPolygonF tape;
    tape << QPointF(-6, -41) << QPointF(6, -41) << QPointF(6, -28)
         << QPointF(0, -31) << QPointF(-6, -28);
    p.drawPolygon(tape);
    stroke(ink, 4.4);
    const double blink = qBound(0., qAbs(t - .69) * 34., 1.);
    for (double x : {-12., 12.})
      p.drawLine(QPointF(x, -17 - 2 * blink), QPointF(x, -17 + 2 * blink));
    stroke(ink, 3.1);
    QPainterPath smile;
    smile.moveTo(-5, -12);
    smile.quadTo(0, -5, 5, -12);
    p.drawPath(smile);
    p.restore();
    stroke(frame, 6.5);
    QPainterPath cart;
    cart.moveTo(8, 28);
    cart.lineTo(15, 28);
    cart.quadTo(20, 28, 21, 34);
    cart.lineTo(28, 60);
    cart.quadTo(30, 67, 37, 67);
    cart.lineTo(87, 67);
    p.drawPath(cart);
    for (int x : {41, 75}) {
      p.setPen(Qt::NoPen);
      p.setBrush(frame);
      p.drawEllipse(QPointF(x, 81), 8, 8);
      p.setBrush(onDark ? ink : Qt::white);
      p.drawEllipse(
          QPointF(x + 1.4 * qSin(2 * angle), 81 + 1.4 * qCos(2 * angle)), 3, 3);
    }
    p.translate(86, 15);
    p.scale(.82 + .2 * roll, .82 + .2 * roll);
    p.setBrush(gold);
    QPainterPath star;
    star.moveTo(0, -10);
    star.quadTo(1, -1, 9, 0);
    star.quadTo(1, 1, 0, 10);
    star.quadTo(-1, 1, -9, 0);
    star.quadTo(-1, -1, 0, -10);
    p.drawPath(star);
  }
};

class Select : public QComboBox {
public:
  explicit Select(QWidget *parent = nullptr) : QComboBox(parent) {
    auto list = new QListView;
    list->setFrameShape(QFrame::NoFrame);
    list->setMouseTracking(true);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    list->setStyleSheet(
        "QListView{border:none;border-radius:0;background:white;outline:0;"
        "padding:0;margin:0;}"
        "QListView::item{padding:8px "
        "12px;min-height:21px;border:0;margin:0;border-radius:0;color:#223953;}"
        "QListView::item:disabled{color:#8998ae;background:#f4f6fa;}"
        "QScrollBar:vertical{background:#eaf0fb;width:12px;margin:0;}"
        "QScrollBar::handle:vertical{background:#829bbe;min-height:25px;border-radius:5px;}"
        "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0;}"
        "QListView::item:hover{background:#f1f6ff;}"
        "QListView::item:selected{background:#e2ecff;color:#164bc0;}");
    setView(list);
    setItemDelegate(new QStyledItemDelegate(list));
    setMaxVisibleItems(8);
    setCursor(Qt::PointingHandCursor);
  }
  void showPopup() override {
    auto popup = qobject_cast<QFrame *>(view()->window());
    if (popup && popup != window()) {
      popup->setFrameStyle(QFrame::NoFrame);
      popup->setObjectName("choiceMenu");
      popup->setStyleSheet("QFrame#choiceMenu{background:white;border:1px "
                           "solid #b9cce5;border-radius:0;padding:0;}");
    }
    view()->setMinimumWidth(qMax(width(), view()->sizeHintForColumn(0) + 34));
    view()->setVerticalScrollBarPolicy(count()>maxVisibleItems() ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAsNeeded);
    QComboBox::showPopup();
    if (count()>maxVisibleItems()) {
      view()->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
      view()->verticalScrollBar()->setFixedWidth(14);
      view()->verticalScrollBar()->show();
    }
    if (!popup || popup == window() || !popup->isVisible() || !count())
      return;

    // Measure the styled rows after Qt lays them out. The native popup may
    // reserve additional menu padding even when the list has no margins.
    auto *list = view();
    list->doItemsLayout();
    int rowsHeight = 0;
    for (int i = 0; i < qMin(count(), maxVisibleItems()); ++i) {
      const auto item = model()->index(i, modelColumn(), rootModelIndex());
      rowsHeight += list->visualRect(item).height();
    }
    const int height = rowsHeight + popup->height() - list->viewport()->height();
    if (rowsHeight > 0 && height < popup->height()) {
      QRect bounds = popup->geometry();
      if (bounds.bottom() < mapToGlobal(QPoint(0, 0)).y())
        bounds.setTop(bounds.bottom() - height + 1);
      else
        bounds.setHeight(height);
      popup->setGeometry(bounds);
      list->scrollTo(list->currentIndex());
    }
  }

protected:
  void paintEvent(QPaintEvent *e) override {
    QComboBox::paintEvent(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(QColor("#59718e"), 1.6, Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    p.translate(width() - 16, height() / 2);
    p.drawPolyline(QPolygon({QPoint(-4, -2), QPoint(0, 2), QPoint(4, -2)}));
  }
};
class OrderRow final : public QStyledItemDelegate {
public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem &,
                 const QModelIndex &) const override {
    return {200, 78};
  }
  void paint(QPainter *p, const QStyleOptionViewItem &o,
             const QModelIndex &idx) const override {
    p->save();
    auto rect = o.rect;
    auto content = idx.data().toString();
    bool selected = o.state & QStyle::State_Selected;
    const bool helping = idx.data(Qt::UserRole).toBool();
    const bool hover = o.state & QStyle::State_MouseOver;
    const auto fill = helping ? (selected ? "#cff4e7" : hover ? "#ddf8ef" : "#effbf6")
                              : (selected ? "#ebf2ff" : hover ? "#f6f9ff" : "#ffffff");
    p->fillRect(rect, QColor(fill));
    if (selected)
      p->fillRect(QRect(rect.left(), rect.top() + 8, 4, rect.height() - 16),
                  QColor(helping ? "#098563" : "#316ce2"));
    p->setPen(QColor("#e6edf5"));
    p->drawLine(rect.bottomLeft() + QPoint(18, 0), rect.bottomRight());
    QString title = content.section('\n', 0, 0),
            hint = content.section('\n', 1);
    auto font = o.font;
    font.setPixelSize(16);
    font.setBold(true);
    p->setFont(font);
    p->setPen(QColor(helping ? "#07694f" : selected ? "#1c4aa9" : "#173552"));
    p->drawText(rect.adjusted(20, 10, -14, -40),
                Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetrics(font).elidedText(title, helping ? Qt::ElideMiddle : Qt::ElideRight,
                                              rect.width() - 36));
    font.setBold(false);
    font.setPixelSize(14);
    p->setFont(font);
    p->setPen(QColor(helping ? "#356d5a" : "#536b86"));
    p->drawText(
        rect.adjusted(20, 38, -14, -11), Qt::AlignLeft | Qt::AlignVCenter,
        QFontMetrics(font).elidedText(hint, Qt::ElideRight, rect.width() - 36));
    p->restore();
  }
};
inline QPixmap symbol(int id, QColor ink, int size = 22) {
  QPixmap pix(size * 2, size * 2);
  pix.fill(Qt::transparent);
  pix.setDevicePixelRatio(2);
  QPainter p(&pix);
  p.setRenderHint(QPainter::Antialiasing);
  p.scale(size / 24., size / 24.);
  p.setPen(QPen(ink, 1.75, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  auto box = [&](int x, int y, int w, int h) {
    p.drawRoundedRect(QRectF(x, y, w, h), 2, 2);
  };
  auto circle = [&](int x, int y, int r) {
    p.drawEllipse(QPointF(x, y), r, r);
  };
  switch (id) {
  case 0:
    box(3, 5, 18, 16);
    p.drawLines(QVector<QLine>{{7, 3, 7, 7},
                               {17, 3, 17, 7},
                               {3, 10, 21, 10},
                               {7, 15, 10, 15},
                               {14, 15, 17, 15}});
    break;
  case 1:
    box(5, 4, 14, 17);
    box(9, 2, 6, 4);
    p.drawLines(QVector<QLine>{{9, 13, 11, 15}, {11, 15, 15, 11}});
    break;
  case 2:
    circle(9, 8, 4);
    p.drawArc(2, 14, 14, 12, 0, 180 * 16);
    p.drawArc(13, 4, 7, 8, -75 * 16, 150 * 16);
    p.drawArc(12, 14, 10, 12, 0, 90 * 16);
    break;
  case 3:
    circle(12, 12, 9);
    p.drawLine(12, 6, 12, 12);
    p.drawLine(12, 12, 16, 15);
    break;
  case 4:
    p.drawLines(QVector<QLine>{
        {4, 20, 21, 20}, {5, 15, 5, 10}, {12, 15, 12, 4}, {19, 15, 19, 7}});
    break;
  case 5:
    circle(12, 12, 9);
    p.drawLine(12, 11, 12, 16);
    p.drawPoint(12, 7);
    break;
  case 6:
    p.drawLines(QVector<QLine>{{2, 4, 5, 4},
                               {5, 4, 8, 16},
                               {8, 16, 21, 16},
                               {10, 6, 20, 6},
                               {20, 6, 20, 12},
                               {10, 12, 20, 12},
                               {10, 6, 10, 12}});
    circle(10, 20, 1);
    circle(19, 20, 1);
    break;
  case 7:
    p.drawLines(QVector<QLine>{
        {3, 8, 20, 8}, {16, 4, 20, 8}, {4, 16, 21, 16}, {4, 16, 8, 20}});
    break;
  }
  return pix;
}
inline const char *theme = R"(
 QWidget{font:15px "Microsoft YaHei UI";color:#203551}
 QWidget#app{background:#f4f7fc}
 QFrame#side{background:qlineargradient(x1:0,y1:0,x2:0,y2:1,stop:0 #122e55,stop:1 #101f39)}
 QLabel#brand{font-size:21px;font-weight:700;color:white}
 QLabel#muted{color:#98b0cd;font-size:13px}
 QLabel#pageTitle{font-size:23px;font-weight:700;color:#102441}
 QFrame#panel{background:white;border:1px solid #e3e9f1;border-radius:12px}
 QTextBrowser,QListWidget{background:white;border:0;outline:0}
 QLabel#hint{font-size:13px;color:#536b86}
 QLabel#serviceSummary{color:#526e8d;font-size:14px;padding-left:12px}
 QFrame#side QPushButton#secondary{color:#d8e6f9;background:transparent;text-align:left;border:0;padding-left:13px}
 QFrame#side QPushButton#secondary:hover{background:#25436b}
 QAbstractButton,QComboBox{min-height:21px}
 QComboBox,QPushButton{background:white;padding:8px 12px;border:1px solid #cfdaeb;border-radius:8px}
 QComboBox{combobox-popup:0;padding:8px 12px 8px 10px;min-width:48px}
 QComboBox:on{border-color:#3765dc;background:#edf4ff}
 QComboBox::item{border:none;outline:none}
 QTableWidget{border:0;border-radius:0;outline:0}

 QHeaderView{border:0;background:#e9eff7}
 QAbstractScrollArea::corner{background:transparent}
 QComboBox::drop-down{width:28px;border:0;background:transparent} QComboBox::down-arrow{image:none;border:none}
 QComboBox:hover,QComboBox:focus,QPushButton:focus{border:1px solid #4883ef}
 QComboBox QAbstractItemView{background:white;selection-background-color:#295fcc;selection-color:white}
 QFrame#panel:hover,QFrame#panel:focus{border:1px solid #b1c8ee} QPushButton:hover{background:#e6edff}
 QPushButton#primary{background:#245dde;border:1px solid #245dde;color:white;font-weight:600;padding:8px 18px}
 QPushButton#primary:hover{background:#1749bc}
 QPushButton#nav{text-align:left;padding:8px 13px;border-radius:9px;background:transparent;border:0;color:#c9d8ee;font-size:15px}
 QPushButton#nav:hover,QPushButton#nav:focus{background:#203c60}
 QPushButton#nav:checked{background:#3067df;color:white;font-weight:600}
 QPushButton:disabled{background:#d9e0ec;color:#657996;border-color:#d9e0ec}
 QHeaderView::section{background:#203e67;color:#ffffff;font-size:15px;font-weight:600;border:0;padding:13px}

 QListView::item:hover{background:#f2f6ff}
 QListView::item:selected{background:#e0eeff;color:#1546a9;border-left:3px solid #2b69d9}
 QTextBrowser{padding:16px}
 QLineEdit,QPlainTextEdit{background:white;border:1px solid #dae4ef;padding:7px;border-radius:8px}
 QLineEdit:focus,QPlainTextEdit:focus{border:1px solid #618dea}
 QListView{border:0;background:white;border-radius:0;padding:0;outline:none}
 QListView::item{margin:0;padding:13px;border:none;border-radius:0}
 QPushButton:pressed{background:#c6dafa} QPushButton#primary:pressed{background:#113c9f}
 QScrollBar:vertical{background:#f4f7fb;width:10px;margin:0}
 QScrollBar::handle:vertical{background:#b5c4da;border-radius:5px;min-height:26px}
 QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0}
 QCheckBox{spacing:7px}
)";
} // namespace ui
