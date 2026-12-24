#pragma once
#include "domain/dispatch.h"
#include <QtWidgets>
namespace display {
inline QString localTime(QString raw) {
  auto dt = QDateTime::fromString(raw.left(19), "yyyy-MM-dd HH:mm:ss");
  if (!dt.isValid())
    return "暂无时间";
  dt.setTimeSpec(Qt::UTC);
  return dt.addSecs(8 * 3600).toString("yyyy-MM-dd HH:mm");
}
inline QString state(QString code) {
  static const QHash<QString, QString> names{
      {"booked", "已预约"},     {"confirming", "等待确认"},
      {"waitlisted", "候补中"}, {"picked_up", "搬运中"},
      {"completed", "已归还"},  {"cancelled", "已取消"},
      {"expired", "已过期"},    {"open", "等待管理员审核"},
      {"accepted", "已通过"},   {"rejected", "已驳回"},
      {"repair", "维修中"},     {"inspection", "检查中"},
      {"disabled", "停用"},     {"available", "正常"}};
  return names.value(code, "状态已更新");
}
inline QString event(QString code) {
  static const QHash<QString, QString> names{
      {"create", "提交预约"},       {"cancel", "取消预约"},
      {"pickup", "已取车"},         {"return", "已归还车辆"},
      {"handoff", "完成交接"},      {"expired", "预约已过期"},
      {"expire", "预约已过期"},     {"confirm", "确认补位"},
      {"promoted", "候补已补位"},   {"reschedule", "预约已改期"},
      {"rate", "已评价"},           {"withdraw", "撤销助搬"},
      {"recruit", "发布助搬"},      {"help", "有同学加入助搬"},
      {"joined", "有同学加入助搬"}, {"leave", "有成员退出助搬"},
      {"message", "收到成员留言"}};
  return names.value(code.section('.', -1), "预约信息已更新");
}
inline QString heading(QString t) {
  return "<p style='font-size:17px;color:#154782'><b>" + t.toHtmlEscaped() +
         "</b></p>";
}
inline QString table(const QList<QStringList> &rows, int highlight=-1) {
  QString h = "<table width='100%' cellspacing='0' cellpadding='10'>";
  int i = 0;
  for (auto row : rows) {
    h += "<tr bgcolor='" +
         QString(!i      ? "#234775"
                 : i % 2 ? "#edf5ff"
                         : "#f7faff") +
         "'>";
    int column=0;
    for (auto t : row) {
      bool marked=i && column==highlight && t!="0 分钟";
      ++column;
      h += (marked ? QString("<td bgcolor='#b6e4df'><b style='color:#085b59'>") : QString("<td>")) +
           (i ? t.toHtmlEscaped().replace("\n","<br>")
              : "<b style='color:white'>" + t.toHtmlEscaped() + "</b>") +
           (marked ? "</b></td>" : "</td>");
    }
    h += "</tr>";
    ++i;
  }
  return h + "</table>";
}
inline bool acceptForm(QWidget *parent, QString title,
                       QList<QPair<QString, QWidget *>> fields,
                       QString hint = {}) {
  QDialog d(parent);
  d.setWindowFlag(Qt::WindowContextHelpButtonHint, false);
  d.setWindowTitle(title);
  d.setMinimumWidth(450);
  auto f = new QFormLayout(&d);
  f->setContentsMargins(24, 20, 24, 20);
  f->setSpacing(15);
  f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  if (!hint.isEmpty()) {
    auto l = new QLabel(hint);
    l->setWordWrap(true);
    l->setStyleSheet("color:#466486;");
    f->addRow(l);
  }
  for (auto item : fields) {
    item.second->setMinimumHeight(36);
    f->addRow(item.first, item.second);
  }
  auto b =
      new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  b->button(QDialogButtonBox::Ok)->setText("确定");
  b->button(QDialogButtonBox::Ok)->setObjectName("primary");
  b->button(QDialogButtonBox::Cancel)->setText("取消");
  f->addRow(b);
  QObject::connect(b, &QDialogButtonBox::accepted, &d, &QDialog::accept);
  QObject::connect(b, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  bool ok = d.exec() == QDialog::Accepted;
  for (auto item : fields)
    item.second->setParent(nullptr);
  return ok;
}
} // namespace display