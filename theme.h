#pragma once
#include <QtWidgets>
namespace ui {
class Select : public QComboBox {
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
 QWidget{font:14px "Microsoft YaHei";color:#203250}
 QWidget#app{background:#f3f6fa}
 QFrame#side{background:#102441}
 QLabel#brand{font-size:21px;font-weight:700;color:white}
 QLabel#muted{color:#98b0cd;font-size:13px}
 QLabel#pageTitle{font-size:24px;font-weight:700;color:#102441}
 QFrame#panel,QTextBrowser,QTableWidget,QListWidget{background:white;border:1px solid #e3e9f1;border-radius:12px}
 QAbstractButton,QComboBox{min-height:21px}
 QComboBox,QPushButton{background:white;padding:8px 12px;border:1px solid #d8e2ef;border-radius:7px}
 QComboBox::drop-down{width:28px;border:0;background:transparent} QComboBox::down-arrow{image:none;border:none}
 QComboBox:hover,QComboBox:focus,QPushButton:focus{border:1px solid #4883ef}
 QComboBox QAbstractItemView{background:white;selection-background-color:#295fcc;selection-color:white}
 QPushButton:hover{background:#e6edff}
 QPushButton#primary{background:#245dde;border:1px solid #245dde;color:white;font-weight:600;padding:8px 18px}
 QPushButton#primary:hover{background:#1749bc}
 QPushButton#nav{text-align:left;padding:12px 14px;border-radius:9px;background:transparent;border:0;color:#c9d8ee;font-size:15px}
 QPushButton#nav:hover,QPushButton#nav:focus{background:#203c60}
 QPushButton#nav:checked{background:#3067df;color:white;font-weight:600}
 QPushButton:disabled{background:#d9e0ec;color:#657996;border-color:#d9e0ec}
 QHeaderView::section{background:#e9eff7;color:#405673;font-weight:600;border:0;padding:11px}
 QListWidget::item{padding:16px;border-bottom:1px solid #edf1f7}
 QListWidget::item:hover{background:#f2f6ff}
 QListWidget::item:selected{background:#deebff;color:#164cba}
 QTextBrowser{padding:16px}
 QScrollBar:vertical{background:#f4f7fb;width:10px;margin:0}
 QScrollBar::handle:vertical{background:#b5c4da;border-radius:5px;min-height:26px}
 QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{height:0}
 QCheckBox{spacing:7px}
)";
} // namespace ui
