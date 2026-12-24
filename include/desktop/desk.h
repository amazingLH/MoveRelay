#pragma once
#include "assistant/companion.h"
#include "desktop/campus.h"
#include "desktop/theme.h"
#include "domain/planner.h"
#include "domain/registration.h"
#include "presentation.h"
#include <QWebSocket>
#include <QtNetwork>
#include <QtWidgets>
// Draw directly in the available space so type and markers stay sharp at any
// DPI.
class LoginBanner final : public QWidget {
  ui::RelayMark mark{true,this};
  void resizeEvent(QResizeEvent *event) override {
    QWidget::resizeEvent(event);
    const qreal s=qBound(.75, qMin(width()/520., height()/720.),1.8);
    const int side=qRound(94*s);
    mark.setGeometry(qRound(width()*.105-5*s),qRound(height()*.295-69*s),side,side);
  }
  void paintEvent(QPaintEvent *) override {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int w = width(), h = height();
    QLinearGradient sky(0, 0, w, h);
    sky.setColorAt(0, QColor("#0d2348"));
    sky.setColorAt(1, QColor("#164e82"));
    p.fillRect(rect(), sky);
    const qreal scale = qBound(.75, qMin(w / 520., h / 720.), 1.8);
    const int left = w * .105;
    auto label = [&](int x, int y, int size, QString text, QColor color,
                     bool bold = false) {
      QFont f("Microsoft YaHei UI");
      f.setPixelSize(qRound(size * scale));
      f.setBold(bold);
      p.setFont(f);
      p.setPen(color);
      p.drawText(x, y, text);
    };
    label(left, h * .13, 24, "MoveRelay", Qt::white, true);
    label(left + qRound(98*scale), h * .295, 54, "搬搭子", Qt::white, true);
    label(left, h * .365, 20, "校园搬运互助与调度平台", QColor("#c6dfff"));
    p.save();
    p.setClipRect(0, h * .45, w, h);
    for (int i = -10; i < 18; ++i) {
      int x = i * w / 6;
      p.setPen(QPen(QColor(145, 196, 255, 36), 1.6 * scale));
      p.drawLine(x, h * .45, x + w * .32, h);
      p.drawLine(x, h, x + w * .66, h * .45);
    }
    p.restore();
    QPointF a(w * .15, h * .81), b(w * .81, h * .555);
    QPolygonF path;
    path << a << QPointF(w * .335, h * .68) << QPointF(w * .635, h * .68) << b;
    p.setPen(QPen(QColor("#6be4c9"), 6 * scale, Qt::SolidLine, Qt::RoundCap,
                  Qt::RoundJoin));
    p.drawPolyline(path);
    p.setBrush(QColor("#153f70"));
    for (auto point : {a, b})
      p.drawEllipse(point, 10 * scale, 10 * scale);
    int side = qRound(68 * scale);
    p.drawPixmap(w * .48 - side / 2, h * .655 - side, side, side,
                 ui::symbol(6, Qt::white, side));
    label(a.x() - 18 * scale, h * .885, 17, "南门", Qt::white);
    label(b.x() - 34 * scale, h * .505, 17, "图书馆", Qt::white);
  }
};
class RouteCaption final : public QLabel {
  QString endpoints, distances;
  void formatRoute() {
    if (endpoints.isEmpty()) return;
    const QString line = endpoints + " · " + distances;
    setText(fontMetrics().horizontalAdvance(line) <= contentsRect().width()
                ? line : endpoints + "\n" + distances);
  }
  void resizeEvent(QResizeEvent *event) override {
    QLabel::resizeEvent(event);
    formatRoute();
  }
public:
  void setRoute(QString path = {}, QString length = {}) {
    endpoints = path;
    distances = length;
    formatRoute();
  }
};

class Desk : public QWidget {
  Companion *assistant = nullptr;
  QLabel *guide = nullptr;
  QHash<QString, QPushButton *> choices;
  void feedback(QString text, bool problem = false) {
    status->setText(text);
    ux::toast(this, text, problem);
    if (assistant)
      assistant->result(text);
  }
  void adapt() {
    O match;
    for (auto v : shown)
      if (QString::number(v.toObject()["id"].toInt()) == selected)
        match = v.toObject();
    const O &j = match;
    bool mine = j["mine"].toBool(), help = j["helping"].toBool(),
         booked = j["state"] == "预约", taken = j["state"] == "搬运中",
         open = filter->currentIndex() == 1;
    const bool member = !open && !j.empty();
    for (QWidget *w :
         QList<QWidget *>{detail, refreshDetail, message, sendMessage})
      w->setVisible(member);
    emptyOrders->setVisible(shown.empty());
    orders->setVisible(!shown.empty());
    emptyOrders->setText(open ? "暂无可加入的助搬请求" : orderDay->currentIndex()?"这一天还没有预约":"暂无预约");
    if (!member)
      detail->clear();
    for (auto b : choices)
      b->hide();
    if (j.empty()) {
      guide->setText(shown.empty() ? (open ? "暂无招募。请让另一位用户预约时选"
                                             "择需要助搬，并检查日期。"
                                           : "暂无记录。去路线与预约提交需求，"
                                             "或打开互助广场帮同学搬运。")
                                   : "请选择订单，下方将显示可执行操作");
      return;
    }
    guide->setText(open ? "加入后占用此时段。可在我的预约中退出。"
                        : ux::hint(j));
    auto show = [this](QString key, bool on) {
      if (choices.contains(key))
        choices[key]->setVisible(on);
    };
    show("move", mine && (booked || j["state"] == "候补"));
    show("rate", j["state"] == "完成");
    show("pass", mine && (taken || booked));
    show("codepickup", mine && booked);
    show("codereturn", mine && taken);
    show("helpers", open && booked);
    show("leave", help && booked);
    show("pickup", mine && booked);
    show("return", mine && taken);
    show("handoff", mine && taken);
    show("confirm", mine && j["state"] == "待确认");
    choices["cancel"]->setText(j["state"] == "候补" ? "退出候补" : "取消预约");
    show("cancel",
         mine && (booked || j["state"] == "候补" || j["state"] == "待确认"));
    show("withdraw",
         mine && booked && j["need"].toBool() && !j["count"].toInt());
    show("recruit", mine && booked && !j["need"].toBool());
  }
  QNetworkAccessManager net;
  QWebSocket channel;
  QString cursor = "0";
  void reconnect() {
    if (token.isEmpty() || channel.state() != QAbstractSocket::UnconnectedState)
      return;
    QUrl endpoint(qEnvironmentVariable("MOVERELAY_EVENTS",
                                       "ws://127.0.0.1:37843/events"));
    if (endpoint.host() != QUrl(base).host() ||
        (endpoint.scheme() != "wss" && endpoint.host() != "127.0.0.1"))
      return;
    QNetworkRequest request(endpoint);
    request.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    QUrlQuery q;
    q.addQueryItem("lastEventId", cursor);
    endpoint.setQuery(q);
    request.setUrl(endpoint);
    channel.open(request);
  }
  QString token, who, base, accountName;
  QLineEdit *login, *password, *note, *message;
  QComboBox *vehicle, *src, *dst, *date, *slot, *duration, *people, *alt,
      *filter;
  QCheckBox *confirm;
  QStackedWidget *pages;
  QListView *orders;
  QStandardItemModel model;
  QLabel *status, *suggestion;
  QPushButton *summary;
  QTextBrowser *detail, *stats;
  QListWidget *inbox;
  QPushButton *moreNotices;
  void loadNotices(bool resetList) {
    const int generation=++noticeGeneration;
    QString path="/notifications";
    if(!resetList) path+="?beforeId="+moreNotices->property("before").toString();
    api(path,{},[this,generation,resetList](O r){
            if(generation!=noticeGeneration) return;
            if(resetList) {
              marker->clear();
              inbox->clear();
              showUnread(r["unread"].toInt());
            }
            moreNotices->setProperty("before",r["nextBeforeId"].toString());
            moreNotices->setVisible(r["notifications"].toArray().size()==50);
            for (auto v : r["notifications"].toArray()) {
              auto n = v.toObject(), payload = n["payload"].toObject();
              auto id = n["id"].toString(), code = n["type"].toString();
              if (marker->text().isEmpty())
                marker->setText(id);
              QString body = "预约单 " + n["orderId"].toString() + "　" +
                             display::event(code);
              if (code == "order.updated" && payload.contains("state"))
                body = "预约单 " + n["orderId"].toString() + "　" +
                       display::state(payload["state"].toString());
              if (!payload["operation"].toString().isEmpty())
                body = "预约单 " + n["orderId"].toString() + "　" +
                       display::event(payload["operation"].toString());
              if (code == "ticket.closed")
                body = "工单 " + payload["id"].toVariant().toString() +
                       (payload["accepted"].toBool() ? " 已通过审核"
                                                     : " 已被驳回");
              const QString helperName=payload.value("helperName").toString();
              if(!helperName.isEmpty())
                body="预约单 "+n["orderId"].toString()+"　"+helperName+
                     (payload.value("operation")=="leave"?" 已退出助搬":" 已加入助搬");
              body = identity(n["ownerName"].toString(),n["role"].toString()) + "  ·  " + body;
              const bool snapshot=payload.contains("durationSlots");
              const auto trip=snapshot?payload:n;
              if(!trip["date"].toString().isEmpty()) {
                int start=trip["slot"].toInt();
                body+=QString(snapshot?"\n通知时用车：":"\n订单记录：")+trip["date"].toString()+"  "+timeAt(start)+"–"+
                  timeAt(start+trip["durationSlots"].toInt())+"　"+
                  (trip["cart"].toInt()?cartLabel(trip["cart"].toInt()):QString("暂无车号"));
              }
              bool read = n["read"].toBool();
              auto item = new QListWidgetItem(
                  (read ? QString("（已读）") : QString("（未读）")) +
                      display::localTime(n["createdAt"].toString()) + "　　 " +
                      body,
                  inbox);
              item->setData(Qt::UserRole, id);
              item->setData(Qt::UserRole + 1, read);
              item->setData(Qt::UserRole + 2, QVariant::fromValue(n));
              auto f = item->font();
              f.setBold(!read);
              item->setFont(f);
              if (id == pickedNotice)
                inbox->setCurrentItem(item);
            }
            if (!inbox->count())
              inbox->addItem("暂无通知");
          },
          "GET");
  }
  QString pickedNotice;
  QComboBox *orderDay;
  QLabel *unreadBadge;
  int noticeGeneration=0;
  void showUnread(int count) {
    unreadBadge->setText(QString("（%1）").arg(count));
    unreadBadge->setVisible(count>0);
  }
  static QString identity(QString name,QString role) {
    return role.isEmpty()?name:name+"（"+role+"）";
  }
  QWidget *panel, *auth, *workspace;
  QLabel *connection;
  QPushButton *admin, *sendMessage, *refreshDetail;
  QLabel *emptyOrders, *marker;
  QScrollArea *viewport;
  Campus *map;
  RouteCaption *routeSummary;
  QPushButton *bookButton;
  QPointer<QLabel> routeHint;
  void promptDestination(const QString &hintText) {
    ux::toast(this, hintText, true);
    routeHint = findChild<QLabel *>("toast");
  }
  void updateRoute() {
    map->a = src->currentData().toInt();
    map->b = dst->currentData().toInt();
    map->update();
    const bool valid = map->ready();
    if (routeHint && (valid || map->blank))
      routeHint->hide();
    bookButton->setEnabled(valid);
    routeSummary->setStyleSheet(
        valid ? "color:#174fc7;font-size:17px;font-weight:bold;"
              : "color:#aa3447;font-size:15px;font-weight:600;");
    if (!valid) routeSummary->setRoute();
    if (map->blank)
      routeSummary->setText("该校区暂无路线");
    else if (map->choosingEnd())
      routeSummary->setText(places().value(map->a) + "　→　请选择终点");
    else if (!valid)
      routeSummary->setText("路线不可用，请更换站点");
    if (!valid)
      routeSummary->setToolTip(routeSummary->text());
    render();
  }
  A jobs, shown, fleet, ledger;
  QTextBrowser *tickets;
  A ticketRows, appealable;
  QComboBox *number, *timeType, *timeNumber;
  void numbers(QComboBox *box, int type, bool booking) {
    if (box->view()->isVisible())
      return;
    const QSignalBlocker block(box);
    int keep = box->currentData().toInt();
    box->clear();
    box->addItem(booking ? "自动分配" : "全部车号", 0);
    for (auto v : fleet) {
      auto row = v.toArray();
      int id = row[0].toInt();
      if (type && type != cartType(id))
        continue;
      QString reason;
      if (booking) {
        int start = slot->currentIndex(),
            end = start + duration->currentIndex() + 1;
        for (auto x : jobs) {
          auto j = x.toObject();
          if (j["date"] == date->currentData().toString() && j["cart"] == id &&
              j["state"] != "取消" && j["state"] != "过期" &&
              j["state"] != "完成" && j["slot"].toInt() < end &&
              endSlot(j) > start)
            reason = "已被预约";
        }
        if (row[1] != "available")
          reason = display::state(row[1].toString());
        if (end > daySlots)
          reason = "超出用车时间";
      }
      box->addItem((type ? QString::number(id) + " 号" : cartLabel(id)) +
                       (reason.isEmpty() ? QString() : "（" + reason + "）"),
                   id);
      if (!reason.isEmpty())
        static_cast<QStandardItemModel *>(box->model())
            ->item(box->count() - 1)
            ->setEnabled(false);
      if (keep == id)
        box->setCurrentIndex(box->count() - 1);
    }
  }
  QPushButton *resolve;
  int pending = 0;
  int preferredId = 0;
  int waitingCost = 3, walkCost = 1, relayBonus = 120;
  QString selected, scrollToChat;
  using Done = std::function<void(O)>;
  void api(QString path, O body, Done done, QString method = "POST", Done failed = {}, QByteArray retryKey = {}) {
    QNetworkRequest req{QUrl(base + path)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token.isEmpty())
      req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    const auto key=retryKey.isEmpty()?QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1():retryKey;
    req.setRawHeader("Idempotency-Key",key);
    req.setRawHeader("X-Request-Id",key);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute,QNetworkRequest::ManualRedirectPolicy);
    auto reply =
        method == "GET" ? net.get(req)
        : method == "DELETE"
            ? net.deleteResource(req)
            : net.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    ++pending;
    auto session = token;
    QTimer::singleShot(10000, reply, [reply] {
      if (reply->isRunning())
        reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [=] {
      --pending;
      reply->deleteLater();
      if (session != token)
        return;
      auto statusCode=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
      auto doc=QJsonDocument::fromJson(reply->readAll());
      const bool lost=!statusCode || (statusCode>=200&&statusCode<300&&statusCode!=204&&!doc.isObject());
      if(lost && method=="POST" && path=="/orders" && retryKey.isEmpty() &&
         reply->error()!=QNetworkReply::SslHandshakeFailedError){
        api(path,body,done,method,failed,key);
        return;
      }
      if(lost || (statusCode>=300 && statusCode<400)){
        if(failed)failed({});
        else if(path.startsWith("/orders")&&method!="GET"){
          feedback("请求结果未确认，请先查看我的预约，避免重复操作。请求号 "+QString::fromLatin1(key.left(8)),true);
          refresh();
        }else feedback("服务未返回有效结果，请检查连接后重试。",true);
        return;
      }
      O r=doc.object();
      if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() ==
          401)
        reset();
      if (reply->error() != QNetworkReply::NoError || r.contains("error")) {
        if (failed) failed(r);
        else feedback(r["error"].toString(reply->errorString()), true);
        return;
      }
      if (!failed && r.contains("ticket"))
        feedback(path.endsWith("/resolve")
                     ? "工单已处理，已通知提交人"
                     : "工单 " + r["ticket"].toString() +
                           " 已提交，等待平台管理员审核，结果见通知中心");
      else if (path.endsWith("/device"))
        feedback("车辆状态已更新");
      done(r);
    });
  }
  void reset() {
    ledger = A{};
    if (assistant) {
      assistant->clear();
      assistant->hide();
    }
    token.clear();
    showUnread(0);
    orderDay->setCurrentIndex(0);
    channel.abort();
    cursor = "0";
    selected.clear();
    viewport->hide();
    marker->clear();
    schedule->setColumnCount(0);
    fleet = A{};
    filter->setCurrentIndex(0);
    pickedNotice.clear();
    auth->show();
    admin->hide();
    tickets->clear();
    resolve->hide();
    jobs = A{};
    shown = A{};
    // Hide unavailable order actions before the stacked layout measures them.
    adapt();
    model.clear();
    inbox->clear();
    detail->clear();
    stats->clear();
    summary->setText({});
    ticketRows = A{};
    appealable = A{};
    note->clear();
    message->clear();
    pages->setCurrentIndex(0);
    if (firstPage)
      firstPage->setChecked(true);
  }
  void refresh(bool reloadDetail=false) {
    if (token.isEmpty() || pending)
      return;
    api(
        "/dashboard", {},
        [this,reloadDetail](O r) {
          jobs = r["jobs"].toArray();
          {
            QSignalBlocker guard(orderDay);
            const auto previous=orderDay->currentData();
            QStringList days;
            for(int i=0;i<date->count();++i) days<<date->itemData(i).toString();
            for(auto v:jobs) {
              const auto j=v.toObject();
              if(j["mine"].toBool()||j["helping"].toBool()) days<<j["date"].toString();
            }
            days.removeDuplicates();
            days.sort();
            orderDay->clear();
            orderDay->addItem("全部预约",QString());
            for(auto day:days) orderDay->addItem(day,day);
            orderDay->setCurrentIndex(qMax(0,orderDay->findData(previous)));
          }
          fleet = r["fleet"].toArray();
          ledger = r["ledger"].toArray();
          who = r["userId"].toString();
          if (!who.isEmpty() && qEnvironmentVariableIsSet("MR_SCOPE"))
            assistant->account(qEnvironmentVariable("MR_SCOPE") + ":" + who +
                               ":" + login->text());
          ticketRows = r["ticketRows"].toArray();
          appealable = r["appealable"].toArray();
          QList<QStringList> rows{
              {"工单","提交人","提交时间", "类型", "关联对象", "情况说明", "审核进度"}};
          for (auto v : ticketRows) {
            auto t = v.toObject();
            bool report = t["kind"] == "report";
            rows.append(QStringList{
                t["id"].toString(),identity(t["author"].toString(),t["role"].toString()),display::localTime(t["createdAt"].toString()), report ? "车辆报修" : "扣分申诉",
                report ? cartLabel(t["ref"].toInt())
                       : "预约单 " + QString::number(t["ref"].toInt()),
                t["text"].toString(), display::state(t["state"].toString())});
          }
          tickets->setHtml(display::heading("工单记录") +
                           "<p>"
                           "由平台管理员审核，处理结果会发送至通知中心。申诉通"
                           "过后自动退回扣分。</p>" +
                           (rows.size() > 1 ? display::table(rows)
                                            : QString("<p>暂无工单</p>")));
          resolve->setVisible(r["roles"].toArray().contains("admin"));
          admin->setVisible(r["roles"].toArray().contains("admin"));
          showUnread(r["unread"].toInt());
          const auto roles=r["roles"].toArray();
          const QString role=roles.contains("student")?"学生":roles.contains("volunteer")?"志愿者":
              roles.contains("teacher")?"教师":roles.contains("staff")?"校内其他人员":"未设置";
          summary->setText(
              QString("用户：%1  ·  身份：%2  ·  信用积分：%3  ·  车辆：%4 辆")
                  .arg(accountName,role)
                  .arg(r["credits"].toInt())
                  .arg(fleet.size()));
          render();
          if(reloadDetail && !selected.isEmpty() && !filter->currentIndex()) showDetail();
        },
        "GET");
  }
  void render() {
    if (token.isEmpty())
      return;
    model.clear();
    shown = A{};
    int keep = -1, finished = 0, waiting = 0;
    QSet<int> closed, personal;
    QVector<O> active;
    for (auto car : fleet)
      if (car.toArray()[1] != "available")
        closed.insert(car.toArray()[0].toInt());
    for (auto v : jobs) {
      O j = v.toObject();
      const bool currentDay=j["date"]==date->currentData().toString();
      QString id = QString::number(j["id"].toInt());
      int s = j["slot"].toInt(), n = j["durationSlots"].toInt();
      bool mine = j["mine"].toBool() || j["helping"].toBool();
      if (currentDay && j["state"] != "取消" && j["state"] != "过期") {
        active << j;
        if (mine && j["state"] != "完成")
          for (int k = s; k < s + n; k++)
            personal.insert(k);
        if (j["state"] == "完成")
          finished++;
        if (j["state"] == "候补")
          waiting++;
      }
      if (filter->currentIndex() == 0
              ? !mine || (orderDay->currentIndex()>0 && j["date"]!=orderDay->currentData().toString())
              : !currentDay || mine || !j["need"].toBool() || j["matched"].toBool() ||
                    j["state"] != "预约")
        continue;
      if (id == selected)
        keep = shown.size();
      const bool helping = j["helping"].toBool();
      const QString state = j["state"].toString();
      QString title = QString("%1 号预约单    %2  %3–%4     %5 → %6")
          .arg(id, j["date"].toString(), timeAt(s), timeAt(s+n),
               places()[j["from"].toInt()], places()[j["to"].toInt()]);
      if (filter->currentIndex()) {
        title.prepend(identity(j["ownerName"].toString(),j["ownerRole"].toString())+" 预约的 ");
      } else {
        const auto owner = helping ? j["ownerName"].toString() : accountName;
        title += "    ·    " + (owner.isEmpty() ? QString("他人") : owner) + " 预约";
        if (helping) title += "（"+accountName+" 参与帮忙）";
      }
      QString hint = cartLabel(j["cart"].toInt()) + QString("    ·    助搬 %1/%2")
          .arg(j["count"].toInt()).arg(j["limit"].toInt());
      if (state!="预约") hint += "    ·    "+state;
      auto item = new QStandardItem(title+"\n"+hint);
      item->setData(helping,Qt::UserRole);
      item->setToolTip(item->text());
      model.appendRow(item);
      shown.append(j);
    }
    numbers(number, vehicle->currentData().toInt(), true);
    numbers(timeNumber, timeType->currentData().toInt(), false);
    schedule->setColumnCount(0);
    for (auto car : fleet) {
      int id = car.toArray()[0].toInt();
      if (timeType->currentData().toInt() &&
          cartType(id) != timeType->currentData().toInt())
        continue;
      if (timeNumber->currentData().toInt() &&
          id != timeNumber->currentData().toInt())
        continue;
      int col = schedule->columnCount();
      schedule->insertColumn(col);
      schedule->setHorizontalHeaderItem(col,
                                        new QTableWidgetItem(cartLabel(id)));
      for (int r = 0; r < daySlots; r++) {
        bool busy = false;
        for (const auto &j : active) {
          int begin = j["slot"].toInt();
          if (j["state"] != "完成" && j["cart"] == id && begin <= r &&
              r < begin + j["durationSlots"].toInt()) {
            busy = true;
            break;
          }
        }
        bool past = QDateTime(date->currentData().toDate(),
                              QTime(8, 0).addSecs(1800 * r)) <=
                    QDateTime::currentDateTime();
        bool off = closed.contains(id);
        auto item = new QTableWidgetItem(off    ? "暂停使用"
                                         : past ? "已过时"
                                         : busy ? "已预约"
                                                : "可预约");
        item->setTextAlignment(Qt::AlignCenter);
        item->setBackground(QColor(off || past ? "#F1F4F8"
                                   : busy      ? "#E8EEFD"
                                               : "#E1F8EF"));
        item->setForeground(QColor(busy ? "#365BAB" : "#116950"));
        schedule->setItem(r, col, item);
      }
    }
    if (keep < 0)
      message->clear();
    if (keep < 0 && !shown.isEmpty()) {
      keep = 0;
      selected = QString::number(shown.first().toObject()["id"].toInt());
      detail->clear();
    }
    if (keep >= 0)
      orders->setCurrentIndex(model.index(keep,0));
    else
      selected.clear();
    adapt();
    int totalSlots = 0;
    QHash<int, int> load;
    QVector<int> heat(daySlots, 0);
    for (auto j : active)
      if (j["cart"].toInt() > 0) {
        int s = j["slot"].toInt();
        for (int k = s; k < qMin(daySlots, s + j["durationSlots"].toInt()); k++) {
          heat[k]++;
          load[j["cart"].toInt()]++;
          totalSlots++;
        }
      }
    QList<QStringList> cars{{"车辆", "当前位置", "运行状态", "当日安排"}};
    for (auto v : fleet) {
      auto c = v.toArray();
      int id = c[0].toInt();
      cars.append(QStringList{cartLabel(id), places().value(c[2].toInt() - 1),
                              display::state(c[1].toString()),
                              QString::number(load[id] * 30) + " 分钟"});
    }
    QStringList overview{"有效预约", "已完成", "候补中", "时段占用率"};
    QStringList values{
        QString::number(active.size()), QString::number(finished),
        QString::number(waiting),
        QString::number(100. * totalSlots / qMax(1, daySlots * fleet.size()), 'f',
                        1) +
            "%"};
    QStringList peak, points;
    for (int i = 0; i < daySlots; ++i)
      if (heat[i])
        peak << "<b style='color:#075e59;background-color:#c7eee8'>　"+timeAt(i)+"–"+timeAt(i+1)+" · "+QString::number(heat[i])+" 辆　</b>";
    for (auto v : ledger)
      points << QString(v.toString()).replace("#", "预约单 ").toHtmlEscaped();
    auto bar = stats->verticalScrollBar();
    int old = bar->value();
    stats->setHtml(
        display::heading("当日概览") + display::table({overview, values}) +
        display::heading("时段分布") +
        (peak.empty() ? QString("暂无安排") : peak.join("　 /　 ")) +
        display::heading("信用积分 · 最近 20 条") +
        (points.empty() ? QString("暂无积分变动") : points.join("<br>")) +
        display::heading("车辆明细") + display::table(cars,3));
    bar->setValue(old);
    preferredId = 0;
    map->pickup = -1;
    map->update();
    if (!map->ready()) {
      suggestion->setText(routeSummary->text());
      suggestion->setToolTip({});
      return;
    }
    QHash<int, int> distances;
    int best = INT_MAX, nearest = -1, pickupScore = INT_MAX, pickupMeters = 0;
    QString why;
    for (int s = slot->currentIndex(); s + duration->currentIndex() < daySlots; s++) {
      int end = s + duration->currentIndex() + 1;
      bool clash = false;
      for (int i = s; i < end; i++)
        clash |= personal.contains(i);
      if (clash ||
          QDateTime(
              QDate::fromString(date->currentData().toString(), Qt::ISODate),
              QTime(8, 0).addSecs(s * 1800)) <= QDateTime::currentDateTime())
        continue;
      for (auto v : fleet) {
        auto car = v.toArray();
        int c = car[0].toInt(), pos = car[2].toInt() - 1;
        if (closed.contains(c) || pos < 0 || pos >= places().size())
          continue;
        if (number->currentData().toInt() && number->currentData().toInt() != c)
          continue;
        if (vehicle->currentData().toInt()
                ? vehicle->currentData().toInt() != cartType(c)
                : (!number->currentData().toInt() && c >= 10))
          continue;
        int last = -1, used = 0;
        bool free = true;
        for (auto j : active)
          if (j["cart"] == c) {
            int a = j["slot"].toInt(), b = a + j["durationSlots"].toInt();
            used += b - a;
            if (j["state"] != "完成" && a < end && b > s)
              free = false;
            if (b <= s && b > last) {
              last = b;
              pos = j["to"].toInt();
            }
          }
        if (!free)
          continue;
        if (!distances.contains(pos))
          distances.insert(pos, map->route(pos, map->a).first);
        int distance = distances.value(pos);
        if (distance >= 100000)
          continue;
        if (nearest < 0)
          nearest = s;
        int wait = (s - slot->currentIndex()) * 30,
            bonus = last == s && distance == 0 ? relayBonus : 0;
        int score = distance * walkCost + wait * waitingCost + used * 5 - bonus;
        if (!wait && score < pickupScore) {
          pickupScore = score;
          pickupMeters = distance;
          map->pickup = pos;
          preferredId = c;
        }
        if (score < best) {
          best = score;
          const QString pickup =
              distance == 0 ? QString("起点取车")
                            : QString("另需取车约 %1 米").arg(distance);
          why = QString("推荐 %1  ·  %2  ·  %3")
                    .arg(timeAt(s), cartLabel(c), pickup);
          if (wait)
            why += QString("  ·  等待 %1 分钟").arg(wait);
          suggestion->setToolTip(
              QString("排序分 "
                      "%1，综合取车距离、等待、车辆负载和接力机会，越低越优先")
                  .arg(score));
        }
      }
    }
    if (nearest < 0)
      suggestion->setToolTip({});
    suggestion->setText(nearest < 0 ? "没有合适的连续时段，可尝试候补或更换日期"
                                    : why + "\n最近空闲 " + timeAt(nearest) +
                                          "   ·   以提交时服务端分配为准");
    const QString pickupText = map->pickup < 0 ? QString("当前时段取车地待定")
        : pickupMeters ? QString("另需取车约 %1 米").arg(pickupMeters)
                       : QString("出发地取车，0 米");
    routeSummary->setRoute(
        QString("%1（出发地）→ %2（目的地）").arg(places().value(map->a), places().value(map->b)),
        QString("搬运约 %1 米（%2）").arg(map->route(map->a, map->b).first).arg(pickupText));
    routeSummary->setToolTip(suggestion->text() + "\n" + suggestion->toolTip());
  }
  O form() {
    return {{"preferredCart", preferredId},
            {"requiredCart", number->currentData().toInt()},
            {"requiredType", vehicle->currentData().toInt()},
            {"from", src->currentData().toInt()},
            {"to", dst->currentData().toInt()},
            {"slot", slot->currentIndex()},
            {"date", date->currentData().toString()},
            {"durationSlots", duration->currentIndex() + 1},
            {"need", people->currentIndex() > 0},
            {"helperLimit", qMax(1, people->currentIndex())},
            {"note", note->text()},
            {"alternatives",
             alt->currentIndex() ? A{alt->currentIndex() - 1} : A{}},
            {"confirm", confirm->isChecked()}};
  }
  bool helperForm(O &body, QString order) {
    QDialog dialog(this);
    dialog.setWindowTitle("确认助搬 · 预约单 "+order);
    dialog.setMinimumWidth(420);
    auto formLayout = new QFormLayout(&dialog);
    formLayout->setContentsMargins(22,20,22,20);
    formLayout->setSpacing(12);
    auto user = new QLineEdit(accountName);
    user->setReadOnly(true);
    auto mobile = new QLineEdit;
    mobile->setPlaceholderText("请输入 11 位中国大陆手机号");
    formLayout->addRow("用户名：",user);
    formLayout->addRow("手机号：",mobile);
    auto hint = new QLabel("确认后占用该时段，手机号仅本人及预约发起人在用车期间可见。");
    hint->setWordWrap(true);
    hint->setStyleSheet("color:#ad3046;font-size:13px");
    formLayout->addRow(hint);
    auto buttons = new QDialogButtonBox;
    buttons->addButton("取消",QDialogButtonBox::RejectRole);
    buttons->addButton("确认助搬",QDialogButtonBox::AcceptRole)->setObjectName("primary");
    formLayout->addRow(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
      if (!validMobile(mobile->text())) {
        hint->setText("手机号格式不正确，请输入 11 位有效的中国大陆手机号。");
        mobile->setFocus();
        return;
      }
      dialog.accept();
    });
    mobile->setFocus();
    const auto session=token;
    if (!dialog.exec() || session!=token) return false;
    body["phone"]=mobile->text();
    return true;
  }
  void action(QString suffix, O payload = {}, QString method = "POST") {
    if ((suffix.isEmpty() || suffix == "/reschedule") && !map->ready())
      return feedback(routeSummary->text(), true);
    if ((suffix.isEmpty() || suffix == "/reschedule") &&
        (map->blank || !(number->model()->flags(number->model()->index(
                             number->currentIndex(), 0)) &
                         Qt::ItemIsEnabled)))
      return feedback(number->currentText().contains("已被预约") ?
                      "该车在该时间段已被预约，请更换车号或时间" :
                      number->currentText()+"，请重新选择车辆或时间", true);
    if (suffix.isEmpty()) {
      for(auto v:jobs) {
        const auto j=v.toObject();
        if ((j["mine"].toBool() || j["helping"].toBool()) && j["date"]==payload["date"] &&
            (j["state"]=="预约" || j["state"]=="待确认" || j["state"]=="搬运中") &&
            j["slot"].toInt()<endSlot(payload) && endSlot(j)>payload["slot"].toInt())
          return feedback("你在该时间段已有预约或助搬安排，请更换时间",true);
      }
    }
    if (suffix=="/helpers" && method=="POST") {
      const auto order=selected;
      if (!helperForm(payload,order) || selected!=order) return;
    }
    if (pending)
      return feedback("上一个请求处理中，请稍候");
    if (!suffix.isEmpty() && selected.isEmpty()) {
      feedback("请先选择订单", true);
      return;
    }
    const auto targetOrder = selected;
    if ((suffix == "/withdraw" || method == "DELETE") &&
        QMessageBox::question(this, "操作确认",
                              suffix == "/withdraw"
                                  ? "撤销助搬并保留车辆预约？"
                                  : "确定退出本次助搬？") != QMessageBox::Yes)
      return;
    if (suffix == "/cancel" &&
        QMessageBox::question(this, "取消", "确认释放本单占用？") !=
            QMessageBox::Yes)
      return;
    if (!suffix.isEmpty() && selected != targetOrder)
      return feedback("订单已切换，请重新选择后操作", true);
    for (auto v : shown)
      if (QString::number(v.toObject()["id"].toInt()) == selected)
        payload["revision"] = v.toObject()["revision"];
    api(
        "/orders" + (suffix.isEmpty() ? QString() : "/" + selected + suffix),
        payload,
        [this, suffix, sentText = payload.value("message").toString()](O r) {
          const QString state = r["state"].toString();
          auto msg = QHash<QString, QString>{{"/withdraw",
                                              "助搬已撤销，车辆预约已保留"},
                                             {"/recruit", "已发布到互助广场"},
                                             {"/confirm", "补位成功"},
                                             {"/message", "消息已发送"},
                                             {"/rate", "评价已提交"},
                                             {"/pickup", "取车成功"},
                                             {"/return", "已归还"},
                                             {"/handoff", "已确认原地交接"},
                                             {"/cancel", "已取消"},
                                             {"/reschedule", "改期已受理"}}
                         .value(suffix, suffix == "/helpers" ? "助搬成员已更新"
                                        : state == "waitlisted"
                                            ? "已加入候补，打开订单查看排位"
                                            : "预约成功");
          if (r["cartId"].toInt() &&
              (suffix.isEmpty() || suffix == "/reschedule"))
            msg += "　" + cartLabel(r["cartId"].toInt());
          feedback(msg + "  ·  预约单 " + r["orderId"].toString());
          if (suffix.isEmpty() || suffix == "/helpers") {
            orderDay->setCurrentIndex(0);
            filter->setCurrentIndex(0);
            selectOrder(r["orderId"].toString());
          }
          if (suffix == "/message" && selected==r.value("orderId").toString()) {
            if (message->text() == sentText) message->clear();
            scrollToChat=selected;
          }
          refresh(suffix=="/message" || suffix.isEmpty() || suffix=="/helpers");
        },
        method);
  }
  QString orderHtml(const QString &id, O r) {
    QStringList members, chat, events;
    const auto memberRoles=r["memberRoles"].toArray();
    for (auto x : r["memberNames"].toArray())
      members << identity(x.toString(),memberRoles.at(members.size()).toString());
    for(auto v:r["conversation"].toArray()) {
      auto line=v.toObject();
      bool mine=line.value("mine").toBool();
      QString gap="<td width='28%'></td>";
      QString bubble=QString("<td bgcolor='%1' align='%2'><small style='color:#506687'>%3　%4</small><br>%5</td>")
        .arg(mine?"#d8eaff":"#ffffff",mine?"right":"left",
             identity(line.value("name").toString(),line.value("role").toString()).toHtmlEscaped(),display::localTime(line.value("time").toString()),
             line.value("body").toString().toHtmlEscaped().replace("\n","<br>"));
      chat<<"<table width='100%' cellspacing='6' cellpadding='9'><tr>"+(mine?gap+bubble:bubble+gap)+"</tr></table>";
    }
    for (auto x : r["timeline"].toArray())
      events << display::localTime(x.toString()) + "　" +
                    display::event(x.toString().section(' ', -1));
    int start = r["slot"].toInt();
    QString info = display::heading("预约单 " + id + "　·　" +
                                   display::state(r["state"].toString())) +
        display::table({{"用车日期", "用车时段", "车辆"},
                        {r["date"].toString(), timeAt(start) + " – " + timeAt(start + slotCount(r)),
                         !r["cartId"].toInt() && (r["state"] == "cancelled" || r["state"] == "expired")
                             ? QString("已结束，无占用") : cartLabel(r["cartId"].toInt())},
                        {"出发地 · " + places().value(r["from"].toInt()),
                         "目的地 · " + places().value(r["to"].toInt()),
                         "助搬需求 · " + QString::number(r["needHelper"].toBool()?r["helperLimit"].toInt():0) + " 人"}}) +
        display::heading("集合与成员") +
        display::table({{"成员用户名", "集合说明","取车截止时间","操作记录"},
                        {members.join("、"), r["note"].toString().isEmpty()
                          ? QString("未填写") : r["note"].toString(),
                          r["state"]=="booked"?display::localTime(r["pickupUTC"].toString()):QString("—"),
                          events.isEmpty()?QString("暂无记录"):events.join("\n")}});
    for (auto contact : r["contacts"].toArray())
      info += "<p><b>助搬联系</b>　" + contact.toString().toHtmlEscaped() + "</p>";
    if (r["position"].toInt())
      info += "<p>候补排位　第 " +
              QString::number(r["position"].toInt()) + " 位</p>";
    if (r["state"] == "confirming")
      info += "<p>确认截止　" +
              display::localTime(r["confirmUTC"].toString()) + "</p>";
    return info+display::heading("成员留言")+
        "<table width='100%' bgcolor='#f1f5fb' cellspacing='0' cellpadding='8'><tr><td>"+
        (chat.isEmpty()?QString("<p align='center' style='color:#637994'>暂无留言</p>"):chat.join(""))+"</td></tr></table>";
  }

  void editBooking(const QString &id,const O &r) {
    QDialog dialog(this);
    dialog.setWindowTitle("预约改期 · "+id+" 号预约单");
    dialog.setMinimumWidth(660);
    QGridLayout g(&dialog);
    g.setContentsMargins(22,20,22,20);
    g.setSpacing(12);
    ui::Select day,origin,target,type,car,start,length,helpers,backup;
    QLineEdit memo(r.value("note").toString());
    memo.setMaxLength(160);
    QCheckBox check("补位后限时确认");
    check.setChecked(r.value("confirm").toBool());
    auto field=[&](int row,int col,QString title,QWidget *editor) {
      g.addWidget(new QLabel(title+"："),row,col,Qt::AlignRight);
      g.addWidget(editor,row,col+1);
    };
    g.setColumnStretch(1,1);
    g.setColumnStretch(3,1);
    for(int i=0;i<date->count();++i) day.addItem(date->itemData(i).toString(),date->itemData(i));
    day.setCurrentIndex(day.findData(r.value("date").toString()));
    for(int i=0;i<src->count();++i) {
      origin.addItem(src->itemText(i),src->itemData(i));
      target.addItem(src->itemText(i),src->itemData(i));
    }
    origin.setCurrentIndex(origin.findData(r.value("from").toInt()));
    target.setCurrentIndex(target.findData(r.value("to").toInt()));
    for(int i=0;i<vehicle->count();++i) type.addItem(vehicle->itemText(i),vehicle->itemData(i));
    int old=r.value("cartId").toInt();
    type.setCurrentIndex(type.findData(cartType(old)));
    for(auto pair:{qMakePair(&start,slot),qMakePair(&length,duration),qMakePair(&helpers,people),qMakePair(&backup,alt)})
      for(int i=0;i<pair.second->count();++i) pair.first->addItem(pair.second->itemText(i));
    start.setCurrentIndex(r.value("slot").toInt());
    length.setCurrentIndex(slotCount(r)-1);
    helpers.setCurrentIndex(r.value("needHelper").toBool()?r.value("helperLimit").toInt(1):0);
    auto alternatives=r.value("alternatives").toArray();
    if(!alternatives.isEmpty()) backup.setCurrentIndex(alternatives.first().toInt()+1);
    field(0,0,"用车日期",&day);
    field(0,2,"助搬人数",&helpers);
    field(1,0,"出发地",&origin);
    field(1,2,"目的地",&target);
    field(2,0,"开始时间",&start);
    field(2,2,"用车时长",&length);
    field(3,0,"车型",&type);
    field(3,2,"车号",&car);
    field(4,0,"备选时段",&backup);
    g.addWidget(&check,4,2,1,2,Qt::AlignRight);
    g.addWidget(new QLabel("备注："),5,0,Qt::AlignRight);
    g.addWidget(&memo,5,1,1,3);
    QLabel hint("改期成功后释放原车和时段，原取车码失效。改期失败将保留原预约。");
    hint.setStyleSheet("color:#ae3046;font-size:13px");
    hint.setWordWrap(true);
    g.addWidget(&hint,6,0,1,4);
    auto refill=[&] {
      int keep=car.count()?car.currentData().toInt():old;
      car.clear();
      car.addItem("自动分配",0);
      int first=start.currentIndex(), end=first+length.currentIndex()+1;
      for(auto v:fleet) {
        auto c=v.toArray();
        int n=c[0].toInt();
        if(type.currentData().toInt() && type.currentData().toInt()!=cartType(n)) continue;
        QString reason;
        for(auto x:jobs) {
          auto j=x.toObject();
          if(j.value("id").toInt()!=id.toInt() && j.value("cart")==n && j.value("date")==day.currentText() &&
             j.value("slot").toInt()<end && endSlot(j)>first &&
             QStringList{"预约","待确认","搬运中"}.contains(j.value("state").toString())) reason="已被预约";
        }
        if(c[1]!="available") reason=display::state(c[1].toString());
        car.addItem(cartLabel(n)+(reason.isEmpty()?QString():"（"+reason+"）"),n);
        if(!reason.isEmpty()) static_cast<QStandardItemModel*>(car.model())->item(car.count()-1)->setEnabled(false);
        if(keep==n) car.setCurrentIndex(car.count()-1);
      }
    };
    for(auto box:{&day,&start,&length,&type})
      connect(box,QOverload<int>::of(&QComboBox::currentIndexChanged),&dialog,refill);
    refill();
    QPushButton ok("确定"),cancel("取消");
    ok.setObjectName("primary");
    g.addWidget(&cancel,7,2);
    g.addWidget(&ok,7,3);
    connect(&cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    connect(&ok,&QPushButton::clicked,&dialog,[&] {
      if(origin.currentData()==target.currentData()) return hint.setText("出发地和目的地不能相同");
      if(day.currentIndex()<0 || start.currentIndex()+length.currentIndex()+1>daySlots ||
         QDateTime(day.currentData().toDate(),QTime(8,0).addSecs(1800*start.currentIndex()))<=QDateTime::currentDateTime())
        return hint.setText("请选择尚未开始且不晚于 22:00 结束的时段");
      if(backup.currentIndex() && (backup.currentIndex()-1<=start.currentIndex() || backup.currentIndex()+length.currentIndex()>daySlots))
        return hint.setText("备选时间应晚于开始时间，且用车结束不得超过 22:00");
      if(!(car.model()->flags(car.model()->index(car.currentIndex(),0)) & Qt::ItemIsEnabled))
        return hint.setText("所选车辆在该时段不可用，请重新选择");
      dialog.accept();
    });
    if(dialog.exec()!=QDialog::Accepted) return;
    O body{{"date",day.currentText()},{"from",origin.currentData().toInt()},{"to",target.currentData().toInt()},
           {"slot",start.currentIndex()},{"durationSlots",length.currentIndex()+1},
           {"requiredCart",car.currentData().toInt()},{"requiredType",type.currentData().toInt()},
           {"need",helpers.currentIndex()>0},{"helperLimit",qMax(1,helpers.currentIndex())},
           {"note",memo.text()},{"confirm",check.isChecked()},{"revision",r.value("revision")},
           {"alternatives",backup.currentIndex()?A{backup.currentIndex()-1}:A{}}};
    api("/orders/"+id+"/reschedule",body,[this,id](O result) {
      date->setCurrentIndex(date->findData(result.value("date").toString()));
      orderDay->setCurrentIndex(0);
      selectOrder(id);
      detail->clear();
      feedback(result.value("state")=="booked"?"改期成功　"+cartLabel(result.value("cartId").toInt()):QString("候补时间已更新"));
      refresh(true);
    });
  }

  void showPass(O r) {
    QDialog d(this);
    d.setWindowTitle(r.value("op")=="return"?"还车码":"取车码");
    QVBoxLayout layout(&d);
    layout.setContentsMargins(24,20,24,20);
    QLabel hint;
    QLineEdit code(r.value("code").toString());
    code.setReadOnly(true);
    code.setAlignment(Qt::AlignCenter);
    code.setMinimumWidth(310);
    code.setStyleSheet("font: bold 25px Consolas;color:#17499b;background:#edf5ff;padding:12px;");
    layout.addWidget(&code);
    layout.addWidget(&hint);
    QHBoxLayout buttons;
    layout.addLayout(&buttons);
    QPushButton copy("复制"),close("关闭");
    copy.setObjectName("primary");
    buttons.addWidget(&copy);
    buttons.addWidget(&close);
    connect(&close,&QPushButton::clicked,&d,&QDialog::accept);
    connect(&copy,&QPushButton::clicked,&d,[&] {
      QApplication::clipboard()->setText(code.text());
      copy.setText("已复制");
    });
    QTimer timer;
    QElapsedTimer elapsed;
    elapsed.start();
    auto tick=[&] {
      int left=r.value("remaining").toInt(120)-int(elapsed.elapsed()/1000);
      if(left>0) hint.setText(QString("剩余 %1 秒有效，重复查看不会延长时间").arg(left));
      else {
        timer.stop(); code.clear(); copy.setEnabled(false);
        hint.setText("已过期，请关闭后重新生成");
      }
    };
    connect(&timer,&QTimer::timeout,&d,tick);
    tick(); timer.start(250);
    d.exec();
  }

  void openNotice(O n, const QString &noticeText) {
    auto dialog = new QDialog(this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    dialog->setWindowTitle("通知详情");
    dialog->resize(qMin(740, width()-48), qMin(580, height()-48));
    auto layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(20, 18, 20, 18);
    auto title = new QLabel(noticeText, dialog);
    title->setTextFormat(Qt::PlainText);
    title->setWordWrap(true);
    title->setStyleSheet("color:#164f99;background:#e7f1ff;padding:13px;border-radius:8px");
    layout->addWidget(title);
    QPointer<QTextBrowser> view = new QTextBrowser(dialog);
    view->setStyleSheet("background:white;border:1px solid #dae6f7;border-radius:8px;padding:12px");
    layout->addWidget(view, 1);
    auto closeButton = new QPushButton("关闭", dialog);
    closeButton->setMinimumWidth(96);
    connect(closeButton, &QPushButton::clicked, dialog, &QDialog::accept);
    layout->addWidget(closeButton, 0, Qt::AlignRight);
    dialog->open();
    auto id = n["orderId"].toString();
    QString prefix;
    if (n["type"] == "ticket.closed") {
      auto payload = n["payload"].toObject();
      auto key = payload["id"].toVariant().toString();
      QString html = display::heading("工单 " + key + (payload["accepted"].toBool() ? " · 已通过" : " · 已驳回"));
      for (auto v : ticketRows) {
        auto t = v.toObject();
        if (t["id"].toString() != key) continue;
        bool repair = t["kind"] == "report";
        html += display::table({{"类型", "关联对象", "情况说明"},
            {repair ? "车辆报修" : "扣分申诉",
             repair ? cartLabel(t["ref"].toInt()) : "预约单 " + QString::number(t["ref"].toInt()),
             t["text"].toString()}});
        if (!repair) id = QString::number(t["ref"].toInt());
        break;
      }
      prefix = html;
      view->setHtml(html);
      if (!id.toULongLong()) return;
    } else {
      view->setPlainText("正在读取预约详情…");
    }
    api("/orders/" + id, {}, [=](O order) {
      if (view) view->setHtml(prefix + orderHtml(id, order));
    }, "GET", [=](O failure) {
      if (view) view->setHtml(prefix + display::heading("暂时无法查看预约详情") +
          failure["error"].toString("请检查连接后重新打开通知。").toHtmlEscaped());
    });
  }

  void selectOrder(const QString &id) {
    if (selected == id) return;
    selected = id;
    message->clear();
    detail->clear();
    scrollToChat.clear();
  }
  void showDetail() {
    if (selected.isEmpty())
      return;
    auto id = selected;
    api(
        "/orders/" + id, {},
        [=](O r) {
          if (selected != id)
            return;
          auto bar=detail->verticalScrollBar();
          int old=bar->value();
          bool bottom=bar->maximum()>0 && old==bar->maximum();
          detail->setHtml(orderHtml(id, r));
          bar->setValue(bottom || scrollToChat==id ? bar->maximum() : old);
          scrollToChat.clear();
        },
        "GET");
  }

  QPushButton *registration, *signIn, *retryButton;
  QTableWidget *schedule;
  QPushButton *firstPage = nullptr;

public:
  std::function<void()> retryConnection;
  bool canSignIn() const {
    return signIn->isEnabled() && registration->isEnabled();
  }
  void connecting(QString notice) {
    signIn->setEnabled(false);
    registration->setEnabled(false);
    retryButton->hide();
    connection->setStyleSheet("");
    connection->setText(notice);
  }
  void disconnected(QString notice) {
    reset();
    password->clear();
    connecting(notice);
    retryButton->show();
  }
  void connected(int http, int ws) {
    base = QString("http://127.0.0.1:%1/api/v1").arg(http);
    qputenv("MOVERELAY_EVENTS",
            QString("ws://127.0.0.1:%1/events").arg(ws).toUtf8());
    status->setToolTip(base);
    connection->setText("●  校园服务已连接");
    connection->setStyleSheet("color:#107565");
    signIn->setEnabled(true);
    registration->setEnabled(true);
  }
  Desk() {
    base =
        qEnvironmentVariable("MOVERELAY_API", "http://127.0.0.1:8080/api/v1");
    QUrl url(base);
    if (url.scheme() != "https" && url.host() != "127.0.0.1")
      base = "http://127.0.0.1:8080/api/v1";
    setWindowTitle("MoveRelay 搬搭子 · 校园搬运互助与调度平台");
    setObjectName("app");
    setStyleSheet(ui::theme);
    resize(1200, 820);
    auto shell = new QVBoxLayout(this);
    shell->setContentsMargins(0, 0, 0, 0);
    shell->setSpacing(0);
    workspace = new QWidget;
    viewport = new QScrollArea;
    viewport->setFrameShape(QFrame::NoFrame);
    viewport->setWidgetResizable(true);
    workspace->setObjectName("workspace");
    workspace->setStyleSheet("QWidget#workspace{background:#f4f7fc}");
    viewport->setWidget(workspace);
    shell->addWidget(viewport);
    auto root = new QVBoxLayout(workspace);
    root->setContentsMargins(20, 10, 20, 8);
    root->setSpacing(8);
    auto row = [](QBoxLayout *l) {
      auto b = new QHBoxLayout;
      l->addLayout(b);
      return b;
    };
    auto btn = [this](QBoxLayout *b, QString s, auto fn) {
      auto p = new QPushButton(s);
      b->addWidget(p);
      connect(p, &QPushButton::clicked, this, fn);
      return p;
    };
    auto top = row(root);
    auto brandMark = new ui::RelayMark(false);
    brandMark->setFixedSize(40,40);
    top->addWidget(brandMark);
    top->setSpacing(8);
    top->addWidget(new QLabel(
        "<b style='font-size:22px;color:#275dda'>MoveRelay 校园服务</b>"));
    summary = new QPushButton;
    summary->setCursor(Qt::PointingHandCursor);
    summary->setStyleSheet(
        "QPushButton{background:transparent;color:#31588a;border:none;padding:"
        "6px 12px;}QPushButton:hover{background:#deeaff;color:#174abd;}");
    connect(summary, &QPushButton::clicked, this, [this] {
      QMessageBox::information(
          this, "信用积分与车队",
          "信用积分记录履约情况。归还车辆加 2 分，完成助搬加 5 分，逾期未取扣 "
          "2 "
          "分。可在报修与申诉中申请复核。\n\n车辆总数包含维修和停用车辆。请在用"
          "车时刻表查看指定日期的空闲情况。");
    });
    summary->setObjectName("serviceSummary");
    top->addWidget(summary);
    top->addStretch();
    auth = new QWidget;
    shell->addWidget(auth);
    auto authBox = new QHBoxLayout(auth);
    authBox->setContentsMargins(0, 0, 0, 0);
    authBox->setSpacing(0);
    auto banner = new LoginBanner;
    banner->setMinimumWidth(300);
    authBox->addWidget(banner, 44);
    auto surface = new QFrame;
    surface->setObjectName("loginSurface");
    surface->setStyleSheet(
        "QFrame#loginSurface{background:white;border:none;}");
    authBox->addWidget(surface, 56);
    auto margin = new QHBoxLayout(surface);
    margin->setContentsMargins(36, 12, 36, 12);
    auto loginPanel = new QWidget;
    loginPanel->setMaximumWidth(460);
    loginPanel->setMinimumWidth(322);
    margin->addWidget(loginPanel);
    auto fields = new QVBoxLayout(loginPanel);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setSpacing(16);
    fields->addStretch();
    auto heading = new QLabel("欢迎使用搬搭子");
    heading->setStyleSheet("font-size:30px;font-weight:bold;color:#10294c");
    fields->addWidget(heading);
    auto intro = new QLabel("预约车辆，找到帮手，把车交给下一位同学。");
    intro->setStyleSheet("color:#516782;font-size:15px");
    intro->setWordWrap(true);
    fields->addWidget(intro);
    fields->addSpacing(14);
    login = new QLineEdit;
    password = new QLineEdit;
    login->setPlaceholderText("账号（3–64 位）");
    login->setToolTip("支持英文字母、数字、点、下划线和短横线");
    password->setPlaceholderText("密码（注册时至少 6 位）");
    password->setToolTip("注册密码至少 6 个字符，最多 128 个 UTF-8 字节");
    password->setEchoMode(QLineEdit::Password);
    for (auto w : {login, password}) {
      fields->addWidget(w);
      w->setMinimumHeight(38);
    }
    auto role = new ui::Select;
    role->addItem("身份：学生","student");
    role->addItem("身份：志愿者","volunteer");
    role->addItem("身份：教师","teacher");
    role->addItem("身份：校内其他人员","staff");
    fields->addWidget(role);
    auto sign = [=](bool reg) {
      if (!canSignIn())
        return;
      if (pending)
        return feedback("正在处理，请稍候");
      if (login->text().trimmed().isEmpty() || password->text().isEmpty())
        return feedback("请填写账号和密码", true);
      const auto account = login->text().trimmed();
      O credentials{{"loginName", account}, {"password", password->text()}};
      if (reg) {
        const auto invalidAccount = registration::accountError(account);
        if (!invalidAccount.isEmpty()) {
          login->setFocus();
          return feedback(invalidAccount, true);
        }
        const auto invalidPassword = registration::passwordError(password->text());
        if (!invalidPassword.isEmpty()) {
          password->setFocus();
          return feedback(invalidPassword, true);
        }
      }
      credentials["role"] = role->currentData().toString();
      login->setText(account);
      api(reg ? "/users" : "/sessions", credentials,
          [=](O r) {
            if (reg) {
              feedback("注册成功，请使用此账号登录");
              password->setFocus();
              return;
            }
            token = r["token"].toString();
            accountName = r["loginName"].toString(account);
            if (token.isEmpty())
              return;
            password->clear();
            auth->hide();
            viewport->show();
            reconnect();
            feedback("登录成功，欢迎使用搬搭子");
            refresh();
          });
    };
    auto buttons = row(fields);
    registration = btn(buttons, "注册", [=] { sign(true); });
    signIn = btn(buttons, "登录", [=] { sign(false); });
    signIn->setObjectName("primary");
    retryButton = btn(fields, "重新连接", [this] {
      if (retryConnection)
        retryConnection();
    });
    fields->setAlignment(retryButton, Qt::AlignRight);
    retryButton->setMinimumWidth(104);
    retryButton->hide();
    connect(password, &QLineEdit::returnPressed, this, [=] { sign(false); });
    for (QWidget *w :
         QList<QWidget *>{login, password, role, signIn, registration})
      w->setMinimumHeight(46);
    connection = new QLabel("校园服务");
    connection->setObjectName("hint");
    connection->setTextFormat(Qt::PlainText);
    connection->setWordWrap(true);
    fields->addWidget(connection);
    fields->addStretch();
    connect(login, &QLineEdit::returnPressed, password,
            [this] { password->setFocus(); });
    panel = new QWidget;
    root->addWidget(panel, 1);
    auto layout = new QHBoxLayout(panel);
    auto side = new QFrame;
    side->setObjectName("side");
    side->setFixedWidth(196);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(22);
    layout->addWidget(side);
    auto nav = new QVBoxLayout(side);
    nav->setContentsMargins(12, 14, 12, 12);
    nav->setSpacing(3);
    auto dayLabel = new QLabel("   用车日期");
    dayLabel->setObjectName("muted");
    nav->addWidget(dayLabel);
    pages = new QStackedWidget;
    layout->addWidget(pages, 1);
    date = new ui::Select;
    for (int i = 0; i < 8; i++) {
      auto d = QDate::currentDate().addDays(i);
      date->addItem(d.toString("MM/dd ddd"), d.toString(Qt::ISODate));
    }
    date->setCurrentIndex(1);
    nav->addWidget(date);
    nav->addSpacing(6);
    auto group = new QButtonGroup(this);
    auto page = [=](QString label, QHBoxLayout **actions = nullptr) {
      auto w = new QWidget;
      auto col = new QVBoxLayout(w);
      int index = pages->addWidget(w);
      auto b = btn(nav, label, [=] { pages->setCurrentIndex(index); });
      b->setCheckable(true);
      b->setObjectName("nav");
      group->addButton(b);
      if (index == 0) {
        firstPage = b;
        b->setChecked(true);
      }
      b->setIcon(
          ui::symbol(QVector<int>{6, 1, 3, 4, 5}.value(index), Qt::white, 19));
      b->setIconSize(QSize(19, 19));
      col->setContentsMargins(0, 0, 0, 0);
      col->setSpacing(10);
      auto pageTitle = new QLabel(label);
      pageTitle->setObjectName("pageTitle");
      if (actions) {
        auto heading = row(col);
        heading->setSpacing(10);
        heading->addWidget(pageTitle, 1, Qt::AlignVCenter);
        *actions = heading;
      } else {
        col->addWidget(pageTitle);
      }
      return col;
    };
    QHBoxLayout *campusHead = nullptr;
    auto reserve = page("路线与预约", &campusHead);
    reserve->setSpacing(6);
    auto school = new ui::Select;
    school->addItems({"东北大学（浑南校区）", "其他（待补充）"});
    campusHead->insertWidget(1, school);
    campusHead->setStretch(0, 0);
    routeSummary = new RouteCaption;
    routeSummary->setWordWrap(true);
    routeSummary->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    campusHead->addWidget(routeSummary, 1);
    map = new Campus;
    reserve->addWidget(map, 1);
    auto grid = new QGridLayout;
    reserve->addLayout(grid);
    grid->setHorizontalSpacing(6);
    grid->setVerticalSpacing(7);
    int routes=0, line=1;
    src = new ui::Select;
    dst = new ui::Select;
    dst->addItem("请选择终点",-1);
    static_cast<QStandardItemModel*>(dst->model())->item(0)->setEnabled(false);
    for (int i = 0; i < places().size(); ++i)
      if (i == 0 || i >= 4) {
        src->addItem(places()[i], i);
        dst->addItem(places()[i], i);
      }
    dst->setCurrentIndex(dst->findData(13));
    int indexes[2]={0,0};
    auto choiceField = [&](int rowIndex, QWidget *widget, QString name) {
      int col = indexes[rowIndex]++ * 2;
      auto caption = new QLabel(name + "：");
      caption->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
      grid->addWidget(caption,rowIndex,col);
      widget->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
      widget->setMinimumWidth(96);
      widget->setStyleSheet("QComboBox{padding:8px 1px 8px 6px;} QComboBox::drop-down{width:23px;}");
      grid->setColumnStretch(col+1,1);
      grid->addWidget(widget,rowIndex,col+1,1,col==6 && !rowIndex ? 2 : 1);
    };
    choiceField(routes, src, "出发地");

    choiceField(routes, dst, "目的地");
    map->picked = [this](int id) {
      if (map->choosingEnd()) {
        dst->setCurrentIndex(dst->findData(id));
        return;
      }
      // Clear the previous destination atomically, including repeated starts.
      {
        QSignalBlocker origin(src), destination(dst);
        src->setCurrentIndex(src->findData(id));
        dst->setCurrentIndex(0);
      }
      updateRoute();
      promptDestination("起点已选，请点击站点选择终点");
    };
    for (auto box : {src, dst})
      connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              [this] {
                if (src->currentData() == dst->currentData()) {
                  QSignalBlocker block(dst);
                  dst->setCurrentIndex(0);
                  promptDestination("起点和终点不能相同，请重新选择终点");
                }
                updateRoute();
              });

    vehicle = new ui::Select;
    timeType = new ui::Select;
    number = new ui::Select;
    timeNumber = new ui::Select;
    for (int i : QList<int>{0} + vehicleTypes) {
      vehicle->addItem(cartName(i), i);
      timeType->addItem(i ? cartName(i) : "全部车型", i);
    }
    vehicle->setToolTip("自动选车只分配人力推车。指定车型或车号后不会自动换型，"
                        "满额时请另选时间。");

    choiceField(routes, vehicle, "车型");
    choiceField(routes, number, "车号");
    slot = new ui::Select;
    duration = new ui::Select;
    people = new ui::Select;
    alt = new ui::Select;
    alt->addItem("不替代");
    for (int i = 0; i < daySlots; i++) {
      slot->addItem(timeAt(i));
      alt->addItem("备选 " + timeAt(i));
    }
    for (int i = 1; i <= 6; i++)
      duration->addItem(QString("%1 分钟").arg(30 * i));
    people->addItem("无需助搬");
    for (int i = 1; i <= 8; i++)
      people->addItem(QString("需要 %1 人").arg(i));
    choiceField(line, slot, "开始时间");
    choiceField(line, duration, "用车时长");
    choiceField(line, people, "助搬人数");
    choiceField(line, alt, "备选时段");
    confirm = new QCheckBox("补位后限时确认");
    confirm->setMinimumWidth(128);
    confirm->setMinimumHeight(40);
    grid->addWidget(confirm,1,8,Qt::AlignRight);
    note = new QLineEdit;
    note->setPlaceholderText("楼栋与集合说明，仅订单成员及管理员可查");
    note->setMaxLength(160);
    note->setMinimumHeight(34);
    suggestion = new QLabel(this);
    suggestion->hide();
    auto submit = new QHBoxLayout;
    grid->addLayout(submit,2,1,1,8);
    submit->setSpacing(10);
    grid->addWidget(new QLabel("备注："),2,0,Qt::AlignRight);
    submit->addWidget(note, 1);
    bookButton = btn(submit, "提交预约", [this] { action("", form()); });
    bookButton->setObjectName("primary");
    updateRoute();
    connect(school, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [=](int i) {
              map->blank = i != 0;
              updateRoute();
              for (auto box :
                   {src, dst, vehicle, number, slot, duration, people, alt})
                box->setEnabled(!i);
              note->setEnabled(!i);
              confirm->setEnabled(!i);
            });
    QHBoxLayout *orderHead=nullptr;
    auto list = page("我的预约",&orderHead);
    auto ordersTitle = static_cast<QLabel *>(orderHead->itemAt(0)->widget());
    orderHead->setStretch(0,0);
    orderDay=new ui::Select;
    orderDay->setAccessibleName("预约日期");
    orderDay->addItem("全部预约",QString());
    orderDay->setMinimumWidth(168);
    orderHead->addWidget(orderDay);
    orderHead->addStretch();
    connect(orderDay,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this] {
      render();
      if(!selected.isEmpty() && !filter->currentIndex()) showDetail();
    });
    filter = new ui::Select;
    filter->setParent(panel);
    auto marketplace = btn(nav, "互助广场", [=] {
      pages->setCurrentIndex(1);
      filter->setCurrentIndex(1);
    });
    marketplace->setObjectName("nav");
    marketplace->setIcon(ui::symbol(2, Qt::white, 19));
    marketplace->setIconSize(QSize(19, 19));
    marketplace->setCheckable(true);
    group->addButton(marketplace);
    auto myOrders = group->buttons().at(1);
    myOrders->setText("我的预约");
    connect(myOrders, &QPushButton::clicked, this,
            [this] { filter->setCurrentIndex(0); });
    filter->addItems({"我的预约 · 含已加入的助搬", "互助广场 · 可加入的订单"});
    filter->hide();
    connect(filter, QOverload<int>::of(&QComboBox::currentIndexChanged),
            ordersTitle, [this,ordersTitle](int i) {
              orderDay->setVisible(!i);
              ordersTitle->setText(i ? "互助广场" : "我的预约");
            });
    guide = new QLabel;
    guide->setWordWrap(true);
    guide->setStyleSheet("color:#2456ad");
    list->addWidget(guide);
    orders = new QListView;
    orders->setModel(&model);
    orders->setItemDelegate(new ui::OrderRow(orders));
    orders->setMouseTracking(true);
    orders->setCursor(Qt::PointingHandCursor);
    orders->setEditTriggers(QAbstractItemView::NoEditTriggers);
    orders->setMinimumHeight(84);
    emptyOrders = new QLabel;
    emptyOrders->setAlignment(Qt::AlignCenter);
    emptyOrders->setStyleSheet("color:#56708d;font-size:18px;background:white");
    list->addWidget(emptyOrders, 1);
    list->addWidget(orders);
    connect(filter, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] {
              selected.clear();
              detail->clear();
              render();
            });
    connect(orders->selectionModel(), &QItemSelectionModel::currentChanged,
            this, [this](QModelIndex i, QModelIndex) {
              if (!i.isValid() || i.row() >= shown.size())
                return;
              auto id =
                  QString::number(shown.at(i.row()).toObject()["id"].toInt());
              if (id == selected)
                return;
              selectOrder(id);
              adapt();
            });
    connect(myOrders, &QPushButton::clicked, this, [this] {
      if (!selected.isEmpty())
        showDetail();
    });
    connect(orders, &QListView::clicked, this, [this](QModelIndex i) {
      selectOrder(QString::number(shown.at(i.row()).toObject()["id"].toInt()));
      detail->clear();
      adapt();
      if (!filter->currentIndex())
        showDetail();
    });
    auto controls = row(list);
    controls->setSpacing(6);
    for (auto pair : QStringList{"确认补位/confirm", "取车/pickup",
                                 "归还/return", "核实原地交接/handoff",
                                 "取消预约/cancel", "我来帮忙/helpers",
                                 "撤销助搬/withdraw", "发布助搬/recruit"})
      choices[pair.section('/', 1)] =
          btn(controls, pair.section('/', 0, 0),
              [=] { action("/" + pair.section('/', 1)); });
    auto verify = controls;
    choices["pass"] = btn(verify, "生成取还码", [this] {
      if (selected.isEmpty())
        return feedback("请先选择本人订单");
      api("/orders/" + selected + "/pass", {}, [this](O r) {
        showPass(r);
      });
    });
    for (QString op : QStringList{"pickup", "return"})
      choices["code" + op] =
          btn(verify, op == "pickup" ? "凭码取车" : "凭码归还", [this, op] {
            auto code = QInputDialog::getText(this, "核验", "输入本单一次性码");
            if (!code.isEmpty())
              action("/" + op, {{"code", code}});
          });
    auto tools = controls;
    choices["leave"] =
        btn(tools, "退出助搬", [this] { action("/helpers", {}, "DELETE"); });
    choices["move"] = btn(tools, "改期", [this] {
      const QString id=selected;
      if(!id.isEmpty()) api("/orders/"+id,{},[this,id](O r){
        if(selected==id) editBooking(id,r);
      },"GET");
    });
    choices["rate"] = btn(tools, "互评", [this] {
      const auto id=selected;
      if(id.isEmpty()) return;
      api("/orders/"+id,{},[this,id](O r){
        if(id!=selected) return;
        ui::Select member;
        const A names=r.value("memberNames").toArray(), ids=r.value("members").toArray();
        for(int i=0;i<qMin(names.size(),ids.size());++i)
          if(ids.at(i).toString()!=who) member.addItem(identity(names.at(i).toString(),r.value("memberRoles").toArray().at(i).toString()),ids.at(i).toString().toInt());
        if(!member.count()) return feedback("该单没有其他可评价的成员");
        QSpinBox stars;
        stars.setRange(1,5);
        stars.setValue(5);
        if(display::acceptForm(this,"成员互评",{{"成员",&member},{"满意度（1–5）",&stars}}) && id==selected)
          action("/rate",{{"stars",stars.value()},{"target",member.currentData().toInt()}});
      },"GET");
    });
    refreshDetail = btn(tools, "刷新详情", [this] { showDetail(); });
    controls->insertStretch(8);
    for (auto name : {"pickup", "return", "confirm", "helpers"})
      choices[name]->setObjectName("primary");
    choices["cancel"]->setStyleSheet(
        "QPushButton{color:#b03145;background:#ffebef;border:none;} "
        "QPushButton:hover{background:#ffdce4;}");
    detail = new QTextBrowser;
    detail->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    detail->setPlaceholderText(
        "点击订单或刷新详情，查看取车时间、助搬成员与留言。");
    list->addWidget(detail);
    auto chat = row(list);
    message = new QLineEdit;
    message->setPlaceholderText("给订单成员留言");
    chat->addWidget(message);
    sendMessage = btn(chat, "发送", [this] {
      action("/message", {{"message", message->text()}});
    });
    QHBoxLayout *notificationsActions = nullptr;
    auto notifications = page("通知中心", &notificationsActions);
    auto noticeButton=group->buttons().last();
    unreadBadge=new QLabel(noticeButton);
    unreadBadge->setAttribute(Qt::WA_TransparentForMouseEvents);
    unreadBadge->setStyleSheet("color:#ff6262;background:transparent;border:none;font-weight:bold;font-size:14px;padding:0;");
    auto badgeLayout=new QHBoxLayout(noticeButton);
    badgeLayout->setContentsMargins(0,0,5,0);
    badgeLayout->addSpacing(99);
    badgeLayout->setSpacing(0);
    badgeLayout->addWidget(unreadBadge,0,Qt::AlignVCenter);
    badgeLayout->addStretch();
    showUnread(0);
    inbox = new QListWidget;
    inbox->setWordWrap(true);
    inbox->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    inbox->setSpacing(3);
    inbox->setFrameShape(QFrame::NoFrame);
    inbox->setCursor(Qt::PointingHandCursor);
    inbox->setStyleSheet(
        "QListWidget{background:white;outline:none;}QListWidget::item{padding:"
        "15px;color:#214474;background:#edf5ff;border-radius:7px;}QListWidget::"
        "item:hover{background:#e0edff;}QListWidget::item:selected{background:#"
        "cbdfff;color:#123d86;}");
    notifications->addWidget(inbox);
    marker = new QLabel;
    marker->setVisible(false);
    notifications->addWidget(marker);
    auto more=btn(notificationsActions,"加载更早通知",[this]{loadNotices(false);});
    moreNotices=more;
    more->hide();
    auto reload = [this] { loadNotices(true); };

    connect(inbox, &QListWidget::itemClicked, this, [=](QListWidgetItem *item) {
      pickedNotice = item->data(Qt::UserRole).toString();
      if (pickedNotice.isEmpty()) return;
      openNotice(item->data(Qt::UserRole + 2).value<O>(), item->text().mid(4).trimmed());
      if (!item->data(Qt::UserRole + 1).toBool())
        api("/orders/" + pickedNotice + "/read", {{"single", true}},
            [=](O) { reload(); });
    });
    btn(notificationsActions, "更新通知", reload);
    btn(notificationsActions, "全部已读", [=] {
      if (marker->text().isEmpty())
        return feedback("暂无可标记的通知");
      api("/orders/" + marker->text() + "/read", {}, [=](O) {
        feedback("全部通知已读");
        reload();
      });
    });
    connect(pages, &QStackedWidget::currentChanged, this, [=](int i) {
      if (auto hint = findChild<QLabel *>("toast"))
        hint->hide();
      if (i == 2 && !token.isEmpty())
        reload();
    });
    QHBoxLayout *fleetPageActions = nullptr;
    auto fleetPage = page("车辆与统计", &fleetPageActions);
    stats = new QTextBrowser;
    stats->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    fleetPage->addWidget(stats);
    btn(fleetPageActions, "导出当日脱敏 CSV", [this] {
      auto path = QFileDialog::getSaveFileName(this, "导出", "schedule.csv",
                                               "CSV (*.csv)");
      if (path.isEmpty())
        return;
      QSaveFile file(path);
      if (!file.open(QIODevice::WriteOnly)) {
        feedback("无法写入", true);
        return;
      }
      file.write("date,slot,duration,cart,state\n");
      for (auto v : jobs) {
        O j = v.toObject();
        if (j["date"] == date->currentData().toString())
          file.write(QString("%1,%2,%3,%4,%5\n")
                         .arg(j["date"].toString())
                         .arg(j["slot"].toInt())
                         .arg(j["durationSlots"].toInt())
                         .arg(j["cart"].toInt())
                         .arg(j["state"].toString())
                         .toUtf8());
      }
      feedback(file.commit() ? "已导出" : "写入失败");
    });
    admin = btn(fleetPageActions, "管理员 · 变更车辆状态", [this] {
      ui::Select car, state;
      for (auto v : fleet) {
        int id = v.toArray()[0].toInt();
        car.addItem(cartLabel(id), id);
      }
      for (QString code :
           QStringList{"available", "inspection", "repair", "disabled"})
        state.addItem(display::state(code), code);
      if (car.count() &&
          display::acceptForm(this, "车辆管理",
                              {{"车辆", &car}, {"更新状态", &state}}))
        api("/orders/" + car.currentData().toString() + "/device",
            {{"status", state.currentData().toString()}},
            [this](O) { refresh(); });
    });
    QHBoxLayout *repairsActions = nullptr;
    auto repairs = page("报修与申诉", &repairsActions);
    tickets = new QTextBrowser;
    repairs->addWidget(tickets);
    for (QString op : QStringList{"report", "appeal"})
      btn(repairsActions, op == "report" ? "车辆报修" : "扣分申诉", [this, op] {
        bool report = op == "report";
        ui::Select ref;
        if (report) {
          for (auto v : fleet) {
            int id = v.toArray()[0].toInt();
            ref.addItem(cartLabel(id), id);
          }
        } else
          for (auto x : appealable)
            ref.addItem("预约单 " + x.toString() + " · 逾期未取（扣 2 分）",
                        x.toString());
        if (!ref.count())
          return feedback(
              report
                  ? "暂无车辆"
                  : "暂无可申诉的逾期扣分。审核中或已通过的记录无需重复提交。",
              true);
        QLineEdit reason;
        reason.setMaxLength(240);
        reason.setPlaceholderText(report ? "请说明故障和位置"
                                         : "请说明未按时取车的原因");
        if (!display::acceptForm(
                this, report ? "车辆报修" : "扣分申诉",
                {{report ? "报修车辆" : "扣分记录", &ref},
                 {"情况说明", &reason}},
                "提交后由平台管理员审核，结果将在通知中心显示。"))
          return;
        if (reason.text().trimmed().isEmpty())
          return feedback("请填写情况说明", true);
        api("/orders/" + ref.currentData().toString() + "/" + op,
            {{"message", reason.text().trimmed()}}, [this](O) { refresh(); });
      });
    resolve = btn(repairsActions, "处理工单", [this] {
      ui::Select ref, decision;
      for (auto v : ticketRows) {
        auto t = v.toObject();
        if (t["state"] == "open")
          ref.addItem("工单 " + t["id"].toString() + " · " +
                          t["text"].toString().left(15),
                      t["id"].toString());
      }
      if (!ref.count())
        return feedback("没有待处理工单");
      decision.addItems({"通过", "驳回"});
      if (display::acceptForm(
              this, "处理工单", {{"待审核", &ref}, {"处理结果", &decision}},
              "通过申诉将自动退回扣分。车辆维修状态请在车辆与统计中设置。"))
        api("/orders/" + ref.currentData().toString() + "/resolve",
            {{"status", decision.currentIndex() ? "rejected" : "accepted"}},
            [this](O) { refresh(); });
    });
    auto timetable = page("用车时刻表");
    auto filters = row(timetable);
    filters->addWidget(new QLabel("车型："));
    timeType->setFixedWidth(154);
    filters->addWidget(timeType);
    filters->addWidget(new QLabel("车号："));
    timeNumber->setFixedWidth(214);
    filters->addWidget(timeNumber);
    filters->addStretch();
    schedule = new QTableWidget(daySlots, 0);
    schedule->horizontalHeader()->setMinimumSectionSize(165);
    schedule->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    schedule->verticalHeader()->setDefaultSectionSize(36);
    schedule->setEditTriggers(QAbstractItemView::NoEditTriggers);
    schedule->setStyleSheet(
        "QTableCornerButton::section{background:#203e67;border:none;} "
        "QHeaderView::section:vertical{padding:6px;background:#edf3fb;color:#"
        "24446b;}");
    schedule->setShowGrid(false);
    schedule->setSelectionMode(QAbstractItemView::NoSelection);
    for (int i = 0; i < daySlots; i++)
      schedule->setVerticalHeaderItem(i, new QTableWidgetItem(timeAt(i)+"–"+timeAt(i+1)));
    timetable->addWidget(schedule, 1);
    connect(schedule, &QTableWidget::cellClicked, this, [=](int r, int col) {
      auto cell = schedule->item(r, col);
      if (!cell || !(cell->flags() & Qt::ItemIsEnabled))
        return;
      ux::toast(this,
                schedule->horizontalHeaderItem(col)->text() + "　" + timeAt(r) +
                    "–" + timeAt(r + 1) + "　" + cell->text(),
                true);
    });
    nav->addStretch();
    assistant = new Companion(
        this, viewport, nav, [this, group](QString v, int id, QString arg, bool ok) {
          if (token.isEmpty())
            return QString("请先登录");
          if(v=="订单进度"){
            int stamp=assistant->epoch();
            auto cb=[this,id,stamp](O response){
              if(!response.value("jobs").isArray()){
                assistant->inventoryReply(stamp,"暂时无法读取订单，请稍后重试。");return;
              }
              QStringList records;
              for(auto item:response.value("jobs").toArray()){
                const auto j=item.toObject();
                if(!j["mine"].toBool()||(id&&j["id"].toInt()!=id))continue;
                auto state=j["state"].toString();
                if(!id&&QStringList{"完成","取消","过期"}.contains(state))continue;
                QString description=state=="预约"?availability::helpText(j):state;
                records<<"• "+j["date"].toString()+" "+label(j)+"　"+description;
                if(records.size()==5)break;
              }
              assistant->inventoryReply(stamp,records.isEmpty()?"没有匹配的个人订单，可在「我的预约」核对。":
                "已查询「我的预约」，最多展示五条。\n"+records.join("\n"),{},O{{"orders",true},{"id",id}});
            };
            api("/dashboard",{},cb,"GET",cb);return QString("正在查询订单进度…");
          }
          if (v == "库存") {
            auto query = availability::parse(arg, form()["date"].toString());
            auto when =
                QDate::fromString(query["date"].toString(), Qt::ISODate);
            if (!when.isValid() || when < QDate::currentDate() ||
                when > QDate::currentDate().addDays(7) ||
                query["begin"].toInt() < 0 || query["end"].toInt() > daySlots)
              return QString(
                  "请选择今天至七天后，08:00 至 22:00，按半小时预约 30 至 180 分钟。");
            struct Batch {
              QMap<QString,A> dates;
              QMap<QString,QString> sources;
              A jobs;
              int remaining=0;
              bool failed=false;
            };
            auto batch=std::make_shared<Batch>();
            const int days=query["days"].toInt();
            const bool plan=query["plan"].toBool()||query["exact"].toBool();
            batch->remaining=days+int(plan);
            const int stamp=assistant->epoch();
            auto receive=[this,stamp,query,batch,plan](QString day,O payload){
              if(batch->failed||stamp!=assistant->epoch())return;
              const auto rows=payload.value(day.isEmpty()?"jobs":"carts");
              if(!rows.isArray()){
                batch->failed=true;
                assistant->inventoryReply(stamp,"未能获取完整数据，请稍后重试。");
                return;
              }
              if(day.isEmpty())batch->jobs=rows.toArray();
              else {
                batch->dates.insert(day,rows.toArray());
                batch->sources[day]=day+" · "+payload.value("inventorySource").toString("来源未标记")+
                    " · 库存版本 "+payload.value("revision").toString()+" · "+QString::number(rows.toArray().size())+" 辆";
              }
              if(--batch->remaining)return;
              auto traced=query;
              traced["sources"]=QStringList(batch->sources.values()).join("\n");
              assistant->inventoryReply(stamp,availability::describe(query,batch->dates,batch->jobs),
                                        batch->dates.value(query.value("date").toString()),traced,batch->jobs);
            };
            for(int offset=0;offset<days;++offset){
              auto day=when.addDays(offset).toString(Qt::ISODate);
              auto cb=[receive,day](O payload){receive(day,payload);};
              api("/slots?date="+day,{},cb,"GET",cb);
            }
            if(plan){
              auto cb=[receive](O payload){receive({},payload);};
              api("/dashboard",{},cb,"GET",cb);
            }
            return plan?QString("正在核对个人日程和车辆库存…"):QString("正在查询校园库存…");
          }
          if (v.startsWith("查看") || v.startsWith("打开")) {
            for(auto b:group->buttons()){
              if(!v.contains(b->text()))continue;
              if(!arg.isEmpty()&&(v.contains("预约")||v.contains("广场")||v.contains("时刻表"))){
                auto target=v.contains("我的预约")?orderDay:date;
                int index=target->findData(arg);if(index>=0)target->setCurrentIndex(index);
              }
              b->click();
              if(v.contains("我的预约")||v.contains("广场"))filter->setCurrentIndex(v.contains("广场")?1:0);
              assistant->hide();raise();activateWindow();return QString("已打开页面");
            }
            return QString("请使用左侧页面全名");
          }
          if(pending)return QString("服务正忙，请稍后再试");
          if(v=="推荐车辆")return suggestion->text();
          if(v=="聊天预约"&&ok){
            const auto body=QJsonDocument::fromJson(arg.toUtf8()).object();
            int index=date->findData(body["date"].toString());
            if(index<0)return QString("日期已不可用，请重新指定预约时间。");
            int stamp=assistant->epoch();
            api("/orders",body,[this,index,stamp,body](O r){
              bool waiting=r.value("state")=="waitlisted";
              QString id=r.value("orderId").toVariant().toString();
              QString text=waiting?"已加入候补，尚未分配车辆。":"预约成功。";
              if(id.isEmpty())text="提交结果待核对。";
              else
                text += "　预约单 " + id;
              text+="\n• 进入「我的预约」查看订单及助搬进度。";
              if(stamp==assistant->epoch()){
                date->setCurrentIndex(index);orderDay->setCurrentIndex(0);selectOrder(id);
              }
              assistant->submitted(stamp,text,body,r);refresh();
            },"POST",[this,stamp](O error){
              assistant->submitted(stamp,error.value("error").toString("提交结果未确认，请先核对「我的预约」，避免重复提交。"));
              refresh();
            });
            return QString("正在提交预约");
          }
          if(v=="改期") {
            const auto key=QString::number(id);
            for(auto x:jobs) {
              auto j=x.toObject();
              if(j.value("id")!=id || !j.value("mine").toBool()) continue;
              if(j.value("state")!="预约" && j.value("state")!="候补") return QString("该预约当前不能改期");
              api("/orders/"+key,{},[this,key](O r){editBooking(key,r);},"GET");
              return QString("请在改期窗口中核对原预约，修改后点击确定。");
            }
            return QString("未找到本人可改期的预约");
          }
          if (v == "预约" && !map->ready())
            return routeSummary->text();
          bool cancelled=false;
          const int stamp=assistant->epoch();
          auto result=agentRoute(
              v, id, arg, ok, jobs, form(), true,
              [this,stamp,v,&cancelled](QString op, int n, O body) {
                if (op=="help" && !helperForm(body,QString::number(n))) {cancelled=true;return;}
                QString suffix = QHash<QString, QString>{{"help", "helpers"},
                                                         {"leave", "helpers"},
                                                         {"start", "pickup"},
                                                         {"finish", "return"}}
                                     .value(op, op);
                QString path = op == "book" ? "/orders"
                                            : "/orders/" + QString::number(n) +
                                                  "/" + suffix;
                api(
                    path, body,
                    [this, op, stamp, v, n](O r) {
                      assistant->submitted(stamp,v+"成功"+(n?QString(" · 编号 %1").arg(n):QString()));
                      if (op == "pass")
                        showPass(r);
                      else if (r.contains("orderId"))
                        feedback("预约单 " + r["orderId"].toString() +
                                 " · " + display::state(r["state"].toString()));
                      refresh();
                    },
                    op == "leave" ? "DELETE" : "POST",[this,stamp,v](O r){
                      assistant->submitted(stamp,v+"未确认。"+r.value("error").toString("请刷新并核对记录。"));
                    });
              });
          return cancelled ? QString("已取消助搬，没有提交联系方式。") : result;
        });
    btn(nav, "刷新", [this] {
      if (pending)
        return feedback("已有请求正在处理");
      feedback("正在同步最新状态");
      refresh();
    });
    btn(nav, "退出登录", [this] {
      if (QMessageBox::question(this, "退出登录", "确认退出当前账号？") !=
          QMessageBox::Yes)
        return;
      api(
          "/sessions/current", {},
          [this](O) {
            reset();
            feedback("已退出登录");
          },
          "DELETE");
    });
    for (auto box : {slot, duration, date, filter, vehicle, number,
                     timeType, timeNumber})
      connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              [this] {
                render();
              });
    for (auto b : side->findChildren<QPushButton *>())
      if (b->text() == "刷新" || b->text() == "退出登录")
        b->setObjectName("secondary");
    // Only page actions should hug their labels. Navigation and login
    // buttons keep the widths of their respective panels.
    for (auto action : pages->findChildren<QPushButton *>()) {
      action->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
      action->setMinimumWidth(
          action->parentWidget() == detail->parentWidget() ? 68 : 104);
      action->setCursor(Qt::PointingHandCursor);
    }
    ux::polish(this);
    status = new QLabel;
    status->setObjectName("hint");
    status->setToolTip(base);
    status->setTextFormat(Qt::PlainText);
    status->setWordWrap(true);
    root->addWidget(status);
    reset();
    auto timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, [this] { refresh(); });
    timer->start(12000);
    connect(&channel, &QWebSocket::disconnected, this, [this] {
      QTimer::singleShot(2500, this, [this] { reconnect(); });
    });
    connect(&channel, &QWebSocket::textMessageReceived, this,
            [this](QString text) {
              auto m = QJsonDocument::fromJson(text.toUtf8()).object();
              auto id = m["id"].toString();
              if (id.toULongLong() <= cursor.toULongLong())
                return;
              cursor = id;
              QTimer::singleShot(250, this, [this] {
                refresh();
                if (!selected.isEmpty() && pages->currentIndex() == 1 &&
                    !filter->currentIndex())
                  showDetail();
              });
            });
    if (QCoreApplication::arguments().contains("--test-ui") &&
        qEnvironmentVariableIsSet("MOVERELAY_UI_TEST_USER") &&
        QUrl(base).host() == "127.0.0.1") {
      login->setText(qEnvironmentVariable("MOVERELAY_UI_TEST_USER"));
      password->setText(qEnvironmentVariable("MOVERELAY_UI_TEST_PASSWORD"));
      QTimer::singleShot(100, this, [=] { sign(false); });
      QTimer::singleShot(3500, this, [this, group, school] {
        int result =
            token.isEmpty() || fleet.isEmpty() || !grab().save("account.png");
        group->buttons().last()->click();
        result |= !schedule->isVisible() ||
                  schedule->columnCount() != fleet.size() ||
                  !schedule->item(0, 0) || !grab().save("schedule.png");
        if (result || !schedule->item(4, 0)) {
          QCoreApplication::exit(1);
          return;
        }
        int before = slot->currentIndex(), pageIndex = pages->currentIndex();
        schedule->cellClicked(4, 0);
        result |= pages->currentIndex() != pageIndex ||
                  slot->currentIndex() != before;
        for (int i = 0; i < places().size(); ++i)
          if (i == 0 || i >= 4)
            for (int j = 0; j < places().size(); ++j)
              if ((j == 0 || j >= 4) && i != j) {
                auto path = map->route(i, j);
                result |= path.first <= 0 || path.first >= 100000 ||
                          path.second.size() < 2;
              }
        result |= map->route(0, 13).second.size() < 4;
        if (fleet.size() == 40) {
          vehicle->setCurrentIndex(vehicle->findData(14));
          slot->setCurrentIndex(17);
          int van = number->findData(17);
          result |=
              van < 0 || !number->itemText(van).contains("已被预约") ||
              bool(number->model()->flags(number->model()->index(van, 0)) &
                   Qt::ItemIsEnabled);
          slot->setCurrentIndex(before);
          vehicle->setCurrentIndex(0);
          timeType->setCurrentIndex(timeType->findData(14));
          result |= schedule->columnCount() != 7;
          timeNumber->setCurrentIndex(timeNumber->findData(17));
          result |=
              schedule->columnCount() != 1 ||
              !schedule->horizontalHeaderItem(0)->text().contains("面包车");
          timeNumber->setCurrentIndex(0);
          timeType->setCurrentIndex(0);
        }
        if (qEnvironmentVariableIsSet("MR_LAYOUT_CHECK")) {
          firstPage->click();
          auto pick = [this](int id) {
            QMouseEvent click(QEvent::MouseButtonPress, map->stationCenter(id),
                              Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(map, &click);
          };
          pick(0);
          result |= bookButton->isEnabled() || form()["to"].toInt() != -1;
          pick(0);
          result |= !map->choosingEnd();
          pick(4);
          result |= !bookButton->isEnabled() ||
                    !routeSummary->text().contains("1204") ||
                    form()["to"].toInt() != 4;
          src->setCurrentIndex(src->findData(19));
          dst->setCurrentIndex(dst->findData(15));
          result |= slot->count()!=28 || schedule->rowCount()!=28 ||
                    vehicle->count()!=11 || src->geometry().left()!=slot->geometry().left() ||
                    src->geometry().right()!=slot->geometry().right();
          alt->showPopup();
          QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
          result |= !alt->view()->verticalScrollBar()->isVisible() || alt->view()->verticalScrollBar()->maximum()<=0;
          alt->hidePopup();
          result |= map->pickup < 0 || !routeSummary->text().contains("另需取车") ||
                    !grab().save("pickup-route.png");
          src->setCurrentIndex(src->findData(5));
          result |= map->choosingEnd() || map->a != 5 ||
                    !routeSummary->text().contains("东门");
          school->setCurrentIndex(1);
          result |=
              bookButton->isEnabled() || routeSummary->text().contains("米");
          school->setCurrentIndex(0);
          pick(0);
          dst->setCurrentIndex(dst->findData(4));
          result |= !map->ready() || !routeSummary->text().contains("1204");
          result |= routeHint && routeHint->isVisible();

          for (auto size :
               {QSize(1024, 650), QSize(1366, 768), QSize(2560, 1350)}) {
            resize(size);
            int i = 0;
            for (auto b : group->buttons()) {
              b->click();
              if (b->text() == "互助广场" ||
                  (b->text() == "我的预约" && shown.empty()))
                result |= message->isVisible() || detail->isVisible();
              if (b->text() == "我的预约" || b->text() == "通知中心") {
                QElapsedTimer wait;
                wait.start();
                while (pending && wait.elapsed() < 2500)
                  QCoreApplication::processEvents(
                      QEventLoop::ExcludeUserInputEvents, 50);
              }
              if (b->text()=="我的预约" && size.width()==1366 && !shown.empty()) {
                const auto original=date->currentData();
                const auto all=shown.size();
                orderDay->setCurrentIndex(orderDay->findData(shown.first().toObject()["date"].toString()));
                result |= !orderDay->currentIndex() || shown.isEmpty() || date->currentData()!=original;
                for(auto v:shown) if(v.toObject()["date"].toString()!=orderDay->currentData().toString()) result=1;
                orderDay->setCurrentIndex(0);
                result |= shown.size()!=all;
                if(qEnvironmentVariable("MR_TEMP_DB")=="1") {
                  bool found=false;
                  for(int row=0;row<model.rowCount();++row) {
                    const auto index=model.index(row,0);
                    if(!index.data(Qt::UserRole).toBool()) continue;
                    result |= !index.data().toString().contains("rest-b 预约（rest-a 参与帮忙）");
                    orders->setCurrentIndex(index);
                    orders->scrollTo(index);
                    found=true;
                    break;
                  }
                  result |= !found;
                }
              }
              if (b->text() == "通知中心" && size.width() == 1366 && inbox->count() &&
                  !inbox->item(0)->data(Qt::UserRole).toString().isEmpty()) {
                result |= !inbox->item(0)->text().contains("\n通知时用车：") || !unreadBadge->isVisible();
                inbox->itemClicked(inbox->item(0));
                QElapsedTimer timer;
                timer.start();
                while (pending && timer.elapsed() < 3000)
                  QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents, 50);
                auto popup = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                result |= !popup;
                if (popup) {
                  auto browser = popup->findChild<QTextBrowser *>();
                  result |= !browser || !browser->toPlainText().contains("用车时段") ||
                            !popup->grab().save("notice-detail.png");
                  popup->close();
                }
              }
              auto current = pages->currentWidget();
              current->layout()->activate();
              QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
              QPushButton *last = nullptr;
              for (auto action : current->findChildren<QPushButton *>()) {
                if (!action->isVisible())
                  continue;
                const QRect bounds(action->mapTo(this, QPoint()), action->size());
                result |= !rect().contains(bounds) ||
                          action->width() < action->sizeHint().width() ||
                          action->width() > 260;
                if (!last || action->x() > last->x())
                  last = action;
              }
              if (last && (current == note->parentWidget() ||
                           current == inbox->parentWidget() ||
                           current == stats->parentWidget() ||
                           current == tickets->parentWidget())) {
                QWidget *anchor = current == note->parentWidget()
                                ? static_cast<QWidget *>(note) : current->findChild<QLabel *>("pageTitle");
                result |= !anchor || last->geometry().right() != current->rect().right() ||
                          qAbs(last->geometry().center().y() -
                               anchor->geometry().center().y()) > 1;
              }
              if (result)
                qWarning() << "UI layout failure at" << size << b->text();
              result |= !grab().save(
                  QString("page-%1-%2.png").arg(size.width()).arg(i++));
            }
          }
          {
            O sample{{"date",date->itemData(1).toString()},{"from",0},{"to",13},{"slot",1},
                     {"durationSlots",2},{"cartId",33},{"needHelper",true},{"helperLimit",2},{"note","南门集合"}};
            QTimer::singleShot(80,this,[&result]{
              auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
              if(!d) {result=1;return;}
              auto fields=d->findChildren<QComboBox*>();
              result |= fields.size()!=9 || fields[4]->currentIndex()!=1 || fields[7]->currentData().toInt()!=33 ||
                        !d->grab().save("reschedule.png");
              d->reject();
            });
            editBooking("7",sample);
            QTimer::singleShot(80,this,[&result]{
              auto d=qobject_cast<QDialog*>(QApplication::activeModalWidget());
              if(!d) {result=1;return;}
              result |= !d->findChild<QLineEdit*>()->isReadOnly() || !d->grab().save("pass.png");
              d->reject();
            });
            showPass({{"code","demo12345678"},{"remaining",88}});
          }
          auto bot = viewport->findChild<QAbstractButton *>("peach");
          auto actions = viewport->findChild<QFrame *>("peachActions");
          if (!bot || !actions || !bot->isVisible()) {
            QCoreApplication::exit(1);
            return;
          }
          auto gesture = [bot](QPoint delta) {
            auto start = bot->mapToGlobal(bot->rect().center());
            auto send = [bot](QEvent::Type type, QPoint pt) {
              QMouseEvent e(type, bot->mapFromGlobal(pt), pt,
                            type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
              QApplication::sendEvent(bot, &e);
            };
            send(QEvent::MouseButtonPress, start);
            send(QEvent::MouseMove, start + delta);
            send(QEvent::MouseButtonRelease, start + delta);
          };
          gesture({1,1});
          result |= !actions->isVisible() || !grab().save("peach-menu.png");
          auto options = actions->findChildren<QPushButton *>();
          if (options.size()!=2) {
            QCoreApplication::exit(1);
            return;
          }
          options.last()->click();
          result |= actions->isVisible() || assistant->isVisible();
          auto oldPos = bot->pos();
          gesture({120,-50});
          result |= bot->pos()!=oldPos+QPoint(120,-50) || actions->isVisible();
          gesture({5000,5000});
          resize(1024,650);
          QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);
          gesture({});
          result |= !viewport->rect().contains(bot->geometry()) ||
                    !viewport->rect().contains(actions->geometry()) ||
                    !actions->isVisible();
          assistant->setAttribute(Qt::WA_DontShowOnScreen);
          options.first()->click();
          result |= !assistant->isVisible() || actions->isVisible();
          result |= !assistant->checkHistory();
          if(qEnvironmentVariable("MR_TEMP_DB")=="1")
            result |= assistant->isVisible()||pages->currentIndex()!=1||filter->currentIndex()!=0;
          reset();
          result |= bot->isVisible() || assistant->isVisible() || actions->isVisible();
          for (auto size :
               {QSize(800, 540), QSize(1200, 716), QSize(1600, 900)}) {
            resize(size);
            auto shot = grab();
            result |= auth->geometry() != rect() || shot.isNull() ||
                      !login->isVisible() ||
                      !shot.save(QString("auth-%1.png").arg(size.width()));
          }
        }

        QCoreApplication::exit(result);
      });
    }
  }
};
