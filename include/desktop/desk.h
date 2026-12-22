#pragma once
#include "assistant/companion.h"
#include "desktop/campus.h"
#include "desktop/theme.h"
#include "domain/planner.h"
#include "domain/registration.h"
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
    label(left, h * .365, 20, "校园搬运互助与推车调度平台", QColor("#c6dfff"));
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
    label(b.x() - 34 * scale, h * .505, 17, "松园宿舍", Qt::white);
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
    emptyOrders->setText(open ? "暂无可加入的助搬请求" : "这一天还没有预约");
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
  QString token, who, base;
  QLineEdit *login, *password, *note, *message;
  QComboBox *vehicle, *src, *dst, *date, *slot, *duration, *people, *alt,
      *filter;
  QCheckBox *confirm;
  QStackedWidget *pages;
  QListView *orders;
  QStringListModel model;
  QLabel *status, *summary, *suggestion;
  QTextBrowser *detail, *inbox, *stats;
  QWidget *panel, *auth, *workspace;
  QLabel *connection;
  QPushButton *admin, *sendMessage, *refreshDetail;
  QLabel *emptyOrders, *marker;
  QScrollArea *viewport;
  Campus *map;
  A jobs, shown, fleet, ledger;
  QPlainTextEdit *tickets;
  QPushButton *resolve;
  int pending = 0;
  int waitingCost = 3, walkCost = 1, relayBonus = 120;
  QString selected;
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
      if (!failed && method != "GET" && path != "/users" && path != "/sessions" &&
          !path.endsWith("/pass"))
        feedback(r.contains("ticket") ? "工单已保存 #" + r["ticket"].toString()
                 : path.endsWith("/read")   ? "通知已标记为已读"
                 : path.endsWith("/device") ? "车辆状态已更新"
                                            : "请求已成功处理");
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
    channel.abort();
    cursor = "0";
    selected.clear();
    viewport->hide();
    marker->clear();
    schedule->setColumnCount(0);
    fleet = A{};
    filter->setCurrentIndex(0);
    auth->show();
    admin->hide();
    tickets->clear();
    resolve->hide();
    jobs = A{};
    shown = A{};
    // Hide unavailable order actions before the stacked layout measures them.
    adapt();
    model.setStringList({});
    inbox->clear();
    detail->clear();
    stats->clear();
    summary->clear();
    note->clear();
    message->clear();
    pages->setCurrentIndex(0);
    if (firstPage)
      firstPage->setChecked(true);
  }
  void refresh() {
    if (token.isEmpty() || pending)
      return;
    api(
        "/dashboard", {},
        [this](O r) {
          jobs = r["jobs"].toArray();
          fleet = r["fleet"].toArray();
          ledger = r["ledger"].toArray();
          who = r["userId"].toString();
          if (!who.isEmpty() && qEnvironmentVariableIsSet("MR_SCOPE"))
            assistant->account(qEnvironmentVariable("MR_SCOPE") + ":" + who +
                               ":" + login->text());
          QStringList lines;
          for (auto v : r["tickets"].toArray())
            lines << v.toString();
          tickets->setPlainText(lines.isEmpty() ? "暂无工单"
                                                : lines.join("\n"));
          resolve->setVisible(r["roles"].toArray().contains("admin"));
          admin->setVisible(r["roles"].toArray().contains("admin"));
          summary->setText(
              QString("账号 %1    ·    信用积分 %2    ·    %3 辆车")
                  .arg(who)
                  .arg(r["credits"].toInt())
                  .arg(fleet.size()));
          render();
        },
        "GET");
  }
  void render() {
    if (token.isEmpty())
      return;
    QStringList labels;
    shown = A{};
    int keep = -1, finished = 0, waiting = 0;
    QSet<int> closed, personal;
    QVector<O> active;
    for (auto car : fleet)
      if (car.toArray()[1] != "available")
        closed.insert(car.toArray()[0].toInt());
    for (auto v : jobs) {
      O j = v.toObject();
      if (j["date"] != date->currentData().toString())
        continue;
      QString id = QString::number(j["id"].toInt());
      int s = j["slot"].toInt(), n = j["durationSlots"].toInt();
      bool mine = j["mine"].toBool() || j["helping"].toBool();
      if (j["state"] != "取消" && j["state"] != "过期") {
        active << j;
        if (mine)
          for (int k = s; k < s + n; k++)
            personal.insert(k);
        if (j["state"] == "完成")
          finished++;
        if (j["state"] == "候补")
          waiting++;
      }
      if (filter->currentIndex() == 0
              ? !mine
              : mine || !j["need"].toBool() || j["matched"].toBool() ||
                    j["state"] != "预约")
        continue;
      if (id == selected)
        keep = labels.size();
      labels
          << QString(
                 "#%1    %2–%3     %4 → %5    ·    %6\n%9    ·    助搬 %7/%8")
                 .arg(id, timeAt(s), timeAt(s + n), places()[j["from"].toInt()],
                      places()[j["to"].toInt()], j["state"].toString())
                 .arg(j["count"].toInt())
                 .arg(j["limit"].toInt())
                 .arg(j["cart"].toInt() ? QString("%1 号%2")
                                              .arg(j["cart"].toInt())
                                              .arg(cartName(j["cart"].toInt()))
                                        : "等待分配");
      shown.append(j);
    }
    model.setStringList(labels);
    schedule->setColumnCount(fleet.size());
    for (int col = 0; col < fleet.size(); ++col) {
      int id = fleet.at(col).toArray().at(0).toInt();
      schedule->setHorizontalHeaderItem(col,
                                        new QTableWidgetItem(cartName(id)));
      for (int r = 0; r < 20; r++) {
        bool busy = false;
        for (const auto &j : active) {
          int begin = j["slot"].toInt();
          if (j["cart"] == id && begin <= r &&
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
        item->setData(Qt::UserRole, busy || id >= vehicle->count() ? 0 : id);
        if (off || past)
          item->setFlags(Qt::NoItemFlags);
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
      orders->setCurrentIndex(model.index(keep));
    else
      selected.clear();
    adapt();
    stats->setPlainText(
        QString("当日有效记录   %1      已完成   %2      候补   %3\n\n")
            .arg(active.size())
            .arg(finished)
            .arg(waiting));
    const QHash<QString, QString> states{{"available", "可用"},
                                         {"inspection", "检查中"},
                                         {"repair", "维修中"},
                                         {"disabled", "停用"}};
    for (auto c : fleet)
      stats->append(
          QString("车辆 %1    %2    %3   %4")
              .arg(c.toArray()[0].toInt())
              .arg(places().value(c.toArray()[2].toInt() - 1),
                   states.value(c.toArray()[1].toString(), "状态未知"))
              .arg(cartName(c.toArray()[0].toInt())));
    int totalSlots = 0;
    QVector<int> heat(20, 0);
    for (auto j : active)
      if (j["cart"].toInt() > 0) {
        int s = j["slot"].toInt();
        for (int k = s; k < qMin(20, s + j["durationSlots"].toInt()); k++) {
          heat[k]++;
          totalSlots++;
        }
      }
    stats->append(
        QString("当日已分配时段占比 %1%")
            .arg(100. * totalSlots / qMax(1, fleet.size() * 20), 0, 'f', 1));
    stats->append("时段占用分布");
    for (int i = 0; i < 20; i++)
      if (heat[i])
        stats->append(timeAt(i) + "    " + QString("■").repeated(heat[i]) +
                      "    " + QString::number(heat[i]));
    stats->append("我的积分流水（最近 20 条）");
    for (auto v : ledger)
      stats->append(v.toString());
    auto cmp = plan::solve(jobs, date->currentData().toString());
    stats->append(
        QString("低车号基线 %1  ·  实际接力机会 %2  ·  三车重排上限 %3")
            .arg(cmp.baselineFeasible ? QString::number(cmp.baseline)
                                      : QString("不可行"))
            .arg(cmp.actual)
            .arg(cmp.optimal));
    int best = INT_MAX, nearest = -1;
    QString why;
    for (int s = slot->currentIndex(); s + duration->currentIndex() < 20; s++) {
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
        if (closed.contains(c) || pos < 0 || pos >= 5)
          continue;
        int last = -1, used = 0;
        bool free = true;
        for (auto j : active)
          if (j["cart"] == c) {
            int a = j["slot"].toInt(), b = a + j["durationSlots"].toInt();
            used += b - a;
            if (a < end && b > s)
              free = false;
            if (b <= s && b > last) {
              last = b;
              pos = j["to"].toInt();
            }
          }
        if (!free)
          continue;
        int distance = map->route(pos, src->currentIndex()).first;
        if (distance >= 100000)
          continue;
        if (nearest < 0)
          nearest = s;
        int wait = (s - slot->currentIndex()) * 30,
            bonus = last == s && distance == 0 ? relayBonus : 0;
        int score = distance * walkCost + wait * waitingCost + used * 5 - bonus;
        if (vehicle->currentIndex() && vehicle->currentIndex() != c)
          score += 100;
        if (score < best) {
          best = score;
          why =
              QString("推荐 %1  ·  %2 号%3     取车距离 %4 米     等待 %5 分钟")
                  .arg(timeAt(s))
                  .arg(c)
                  .arg(cartName(c))
                  .arg(distance)
                  .arg(wait);
          suggestion->setToolTip(
              QString("综合分 %1（越低越好）\n路程 %2  ·  等待 %3  ·  负载 %4  "
                      "·  接力奖励 %5  ·  非首选 %6")
                  .arg(score)
                  .arg(distance * walkCost)
                  .arg(wait * waitingCost)
                  .arg(used * 5)
                  .arg(bonus)
                  .arg(vehicle->currentIndex() && vehicle->currentIndex() != c
                           ? 100
                           : 0));
        }
      }
    }
    if (nearest < 0)
      suggestion->setToolTip({});
    suggestion->setText(nearest < 0 ? "没有合适的连续时段，可尝试候补或更换日期"
                                    : why + "\n最近空闲 " + timeAt(nearest) +
                                          "   ·   以提交时服务端分配为准");
  }
  O form() {
    return {{"preferredCart", vehicle->currentIndex()},
            {"from", src->currentIndex()},
            {"to", dst->currentIndex()},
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
  void action(QString suffix, O payload = {}, QString method = "POST") {
    if (pending)
      return feedback("上一个请求处理中，请稍候");
    if (!suffix.isEmpty() && selected.isEmpty()) {
      feedback("请先选择订单", true);
      return;
    }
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
    for (auto v : shown)
      if (QString::number(v.toObject()["id"].toInt()) == selected)
        payload["revision"] = v.toObject()["revision"];
    api(
        "/orders" + (suffix.isEmpty() ? QString() : "/" + selected + suffix),
        payload,
        [this, suffix](O r) {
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
          feedback(msg + "  #" + r["orderId"].toString());
          if (suffix.isEmpty() || suffix == "/helpers") {
            filter->setCurrentIndex(0);
            selected = r["orderId"].toString();
          }
          if (suffix == "/message")
            message->clear();
          refresh();
        },
        method);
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
          QStringList lines;
          lines << QString("订单 #%1   %2   车号 %3   版本 %4")
                       .arg(id, r["state"].toString())
                       .arg(r["cartId"].toInt())
                       .arg(r["revision"].toInt());
          lines << "集合说明  " + r["note"].toString()
                << "取车截止 UTC  " + r["pickupUTC"].toString();
          if (r["position"].toInt())
            lines << "排位 " + QString::number(r["position"].toInt()) + "  " +
                         r["skipReason"].toString();
          if (r["state"] == "confirming")
            lines << "确认截止 UTC  " + r["confirmUTC"].toString();
          for (auto k : {"members", "messages", "timeline"}) {
            lines << QStringList{"成员编号", "消息", "事件记录"}
                    [QStringList{"members", "messages", "timeline"}.indexOf(k)];
            for (auto x : r[k].toArray())
              lines << x.toString();
          }
          detail->setPlainText(lines.join("\n"));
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
    setWindowTitle("MoveRelay 搬搭子 · 校园搬运互助与推车调度平台");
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
        "<b style='font-size:22px;color:#275dda'>MoveRelay</b>　校园服务"));
    summary = new QLabel;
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
    auto intro = new QLabel("预约推车，找到帮手，把车交给下一位同学。");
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
    role->addItem("注册身份 · 学生");
    role->addItem("注册身份 · 志愿者");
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
        credentials["role"] = role->currentIndex() ? "volunteer" : "student";
      }
      login->setText(account);
      api(reg ? "/users" : "/sessions", credentials,
          [=](O r) {
            if (reg) {
              feedback("注册成功，请使用此账号登录");
              password->setFocus();
              return;
            }
            token = r["token"].toString();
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
    auto reserve = page("路线与预约");
    map = new Campus;
    reserve->addWidget(map, 1);
    auto routes = row(reserve);
    src = new ui::Select;
    dst = new ui::Select;
    src->addItems(places());
    dst->addItems(places());
    dst->setCurrentIndex(1);
    auto choiceField = [](QHBoxLayout *layout, QWidget *widget, QString name) {
      auto col = new QVBoxLayout;
      col->setSpacing(5);
      auto caption = new QLabel(name);
      caption->setObjectName("hint");
      col->addWidget(caption);
      col->addWidget(widget);
      layout->addLayout(col, 1);
    };
    routes->setSpacing(12);
    choiceField(routes, src, "出发地");

    choiceField(routes, dst, "目的地");
    auto avoid = new QCheckBox("避开台阶");
    avoid->setChecked(true);
    avoid->setMinimumWidth(155);
    avoid->setMinimumHeight(40);
    routes->addWidget(avoid, 0, Qt::AlignBottom);
    connect(avoid, &QCheckBox::toggled, this, [this](bool b) {
      map->avoid = b;
      map->update();
      render();
    });
    map->changed = [this](int a, int b) {
      src->setCurrentIndex(a);
      dst->setCurrentIndex(b);
    };
    auto line = row(reserve);
    vehicle = new ui::Select;
    for (int i = 0; i <= 3; i++)
      vehicle->addItem(cartName(i));
    vehicle->setToolTip(
        "优先分配所选车型，若无空闲会自动改派。候补转正时自动选车。");
    line->setSpacing(10);
    choiceField(line, vehicle, "优先车型");
    slot = new ui::Select;
    duration = new ui::Select;
    people = new ui::Select;
    alt = new ui::Select;
    alt->addItem("不接受替代");
    for (int i = 0; i < 20; i++) {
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
    confirm->setMinimumWidth(155);
    confirm->setMinimumHeight(40);
    line->addWidget(confirm, 0, Qt::AlignBottom);
    note = new QLineEdit;
    note->setPlaceholderText("楼栋与集合说明，仅订单成员及管理员可查");
    note->setMaxLength(160);
    note->setMinimumHeight(34);
    reserve->addWidget(note);
    suggestion = new QLabel;
    suggestion->setWordWrap(true);
    suggestion->setStyleSheet("color:#244e82;font-size:14px;padding:4px 0");
    auto submit = row(reserve);
    submit->setSpacing(10);
    submit->addWidget(suggestion, 1, Qt::AlignVCenter);
    btn(submit, "推荐偏好", [this] {
      waitingCost = QInputDialog::getInt(this, "推荐权重", "每分钟等待成本",
                                         waitingCost, 0, 50);
      relayBonus = QInputDialog::getInt(this, "推荐权重", "接力奖励",
                                        relayBonus, 0, 500);
      render();
    });
    btn(submit, "提交预约", [this] {
      action("", form());
    })->setObjectName("primary");
    auto list = page("我的预约");
    auto ordersTitle = static_cast<QLabel *>(list->itemAt(0)->widget());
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
            ordersTitle, [ordersTitle](int i) {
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
              message->clear();
              selected = id;
              detail->clear();
              adapt();
            });
    connect(orders, &QListView::clicked, this, [this](QModelIndex i) {
      selected = QString::number(shown.at(i.row()).toObject()["id"].toInt());
      detail->clear();
      adapt();
      if (!filter->currentIndex())
        showDetail();
    });
    auto controls = row(list);
    controls->addStretch();
    for (auto pair : QStringList{
             "确认补位/confirm", "取车/pickup", "归还/return",
             "核实原地交接/handoff", "取消预约或退出候补/cancel",
             "我来帮忙/helpers", "撤销助搬/withdraw", "发布助搬/recruit"})
      choices[pair.section('/', 1)] =
          btn(controls, pair.section('/', 0, 0),
              [=] { action("/" + pair.section('/', 1)); });
    auto verify = row(list);
    verify->addStretch();
    choices["pass"] = btn(verify, "生成取还码", [this] {
      if (selected.isEmpty())
        return feedback("请先选择本人订单");
      api("/orders/" + selected + "/pass", {}, [this](O r) {
        QMessageBox::information(this, "两分钟有效", r["code"].toString());
      });
    });
    for (QString op : QStringList{"pickup", "return"})
      choices["code" + op] =
          btn(verify, op == "pickup" ? "凭码取车" : "凭码归还", [this, op] {
            auto code = QInputDialog::getText(this, "核验", "输入本单一次性码");
            if (!code.isEmpty())
              action("/" + op, {{"code", code}});
          });
    auto tools = row(list);
    tools->addStretch();
    choices["leave"] =
        btn(tools, "退出助搬", [this] { action("/helpers", {}, "DELETE"); });
    choices["move"] = btn(tools, "按预约页表单改期", [this] {
      if (QMessageBox::question(this, "改期",
                                "使用路线与预约页当前设置改期？") ==
          QMessageBox::Yes)
        action("/reschedule", form());
    });
    choices["rate"] = btn(tools, "互评", [this] {
      bool ok = false;
      int id = QInputDialog::getInt(this, "互评", "对方成员编号", 1, 1, INT_MAX,
                                    1, &ok);
      if (!ok)
        return;
      int n = QInputDialog::getInt(this, "互评", "评分", 5, 1, 5, 1, &ok);
      if (!ok)
        return;
      action("/rate", {{"stars", n}, {"target", id}});
    });
    refreshDetail = btn(tools, "刷新详情", [this] { showDetail(); });
    detail = new QTextBrowser;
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
    inbox = new QTextBrowser;
    notifications->addWidget(inbox);
    marker = new QLabel;
    marker->setVisible(false);
    notifications->addWidget(marker);
    auto reload = [=] {
      marker->clear();
      inbox->setPlaceholderText("正在读取通知…");
      api(
          "/notifications", {},
          [=](O r) {
            QStringList lines;
            for (auto v : r["notifications"].toArray()) {
              O n = v.toObject();
              if (lines.empty())
                marker->setText(n["id"].toString());
              lines << (n["read"].toBool() ? "已读  " : "未读  ") +
                           n["createdAt"].toString() + "    #" +
                           n["orderId"].toString() + "    " +
                           n["type"].toString();
            }
            inbox->setPlainText(lines.empty() ? "暂无通知" : lines.join("\n"));
          },
          "GET");
    };
    btn(notificationsActions, "更新通知", reload);
    btn(notificationsActions, "全部已读", [=] {
      if (marker->text().isEmpty())
        return feedback("暂无可标记的通知");
      api("/orders/" + marker->text() + "/read", {}, [=](O) { reload(); });
    });
    connect(pages, &QStackedWidget::currentChanged, this, [=](int i) {
      if (i == 2 && !token.isEmpty())
        reload();
    });
    QHBoxLayout *fleetPageActions = nullptr;
    auto fleetPage = page("车辆与统计", &fleetPageActions);
    stats = new QTextBrowser;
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
      int id = QInputDialog::getInt(this, "车辆管理", "车号", 1, 1);
      auto state = QInputDialog::getItem(
          this, "状态", "选择状态",
          {"available", "inspection", "repair", "disabled"}, 0, false);
      if (!state.isEmpty())
        api("/orders/" + QString::number(id) + "/device", {{"status", state}},
            [this](O) { refresh(); });
    });
    QHBoxLayout *repairsActions = nullptr;
    auto repairs = page("报修与申诉", &repairsActions);
    tickets = new QPlainTextEdit;
    tickets->setReadOnly(true);
    repairs->addWidget(tickets);

    for (QString op : QStringList{"report", "appeal"})
      btn(repairsActions, op == "report" ? "车辆报修" : "扣分申诉", [this, op] {
        bool ok = false;
        int id = QInputDialog::getInt(this, "提交工单",
                                      op == "report" ? "车号" : "逾期订单号", 1,
                                      1, INT_MAX, 1, &ok);
        if (!ok)
          return;
        auto reason = QInputDialog::getText(this, "工单", "情况说明");
        if (!reason.trimmed().isEmpty())
          api("/orders/" + QString::number(id) + "/" + op,
              {{"message", reason}}, [this](O) { refresh(); });
      });
    resolve = btn(repairsActions, "处理工单", [this] {
      bool ok = false;
      int id =
          QInputDialog::getInt(this, "处理", "工单号", 1, 1, INT_MAX, 1, &ok);
      if (!ok)
        return;
      auto choice =
          QInputDialog::getItem(this, "处理结果", "通过扣分申诉将自动冲正",
                                {"通过", "驳回"}, 0, false, &ok);
      if (ok)
        api("/orders/" + QString::number(id) + "/resolve",
            {{"status", choice == "通过" ? "accepted" : "rejected"}},
            [this](O) { refresh(); });
    });
    auto timetable = page("用车时刻表");
    timetable->addWidget(
        new QLabel("选择时段可带入预约页，车辆按实际库存分配。"));
    schedule = new QTableWidget(20, 0);
    schedule->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    schedule->verticalHeader()->setDefaultSectionSize(36);
    schedule->setEditTriggers(QAbstractItemView::NoEditTriggers);
    schedule->setStyleSheet(
        "QTableCornerButton::section{background:#203e67;border:none;} "
        "QHeaderView::section:vertical{padding:6px;background:#edf3fb;color:#"
        "24446b;}");
    schedule->setShowGrid(false);
    schedule->setSelectionMode(QAbstractItemView::NoSelection);
    for (int i = 0; i < 20; i++)
      schedule->setVerticalHeaderItem(i, new QTableWidgetItem(timeAt(i)));
    timetable->addWidget(schedule, 1);
    connect(schedule, &QTableWidget::cellClicked, this, [=](int r, int col) {
      auto cell = schedule->item(r, col);
      if (!cell || !(cell->flags() & Qt::ItemIsEnabled))
        return;
      // Changing the slot rebuilds the table and invalidates cell.
      const int preferred = cell->data(Qt::UserRole).toInt();
      slot->setCurrentIndex(r);
      vehicle->setCurrentIndex(preferred);
      duration->setCurrentIndex(0);
      firstPage->click();
      feedback("已选 " + timeAt(r) + "，请确认路线与时长后提交");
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
                "已查询「我的预约」，最多展示五条。\n"+records.join("\n"));
            };
            api("/dashboard",{},cb,"GET",cb);return QString("正在查询订单进度…");
          }
          if (v == "库存") {
            auto query = availability::parse(arg, form()["date"].toString());
            auto when =
                QDate::fromString(query["date"].toString(), Qt::ISODate);
            if (!when.isValid() || when < QDate::currentDate() ||
                when > QDate::currentDate().addDays(7) ||
                query["begin"].toInt() < 0 || query["end"].toInt() > 20)
              return QString(
                  "请选择今天至七天后，08:00 至 18:00，按半小时预约 30 至 120 分钟。");
            struct Batch {
              QMap<QString,A> dates;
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
              else batch->dates.insert(day,rows.toArray());
              if(--batch->remaining)return;
              assistant->inventoryReply(stamp,availability::describe(query,batch->dates,batch->jobs));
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
                int index=date->findData(arg);if(index>=0)date->setCurrentIndex(index);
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
            api("/orders",body,[this,index,stamp](O r){
              bool waiting=r.value("state")=="waitlisted";
              QString id=r.value("orderId").toVariant().toString();
              QString text=waiting?"已加入候补，尚未分配车辆。":"预约成功。";
              if(id.isEmpty())text="提交结果待核对。";
              else text+="　订单 #"+id;
              text+="\n• 进入「我的预约」查看订单及助搬进度。";
              if(stamp==assistant->epoch()){
                date->setCurrentIndex(index);selected=id;
              }
              assistant->submitted(stamp,text);refresh();
            },"POST",[this,stamp](O error){
              assistant->submitted(stamp,error.value("error").toString("提交结果未确认，请先核对「我的预约」，避免重复提交。"));
              refresh();
            });
            return QString("正在提交预约");
          }
          return agentRoute(
              v, id, arg, ok, jobs, form(), true,
              [this](QString op, int n, O body) {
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
                    [this, op](O r) {
                      if (op == "pass")
                        QMessageBox::information(this, "两分钟有效",
                                                 r["code"].toString());
                      else if (r.contains("orderId"))
                        feedback("服务已处理 #" + r["orderId"].toString() +
                                 " · " + r["state"].toString());
                      refresh();
                    },
                    op == "leave" ? "DELETE" : "POST");
              });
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
    for (auto box : {src, dst, slot, duration, date, filter, vehicle})
      connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              [this] {
                map->a = src->currentIndex();
                map->b = dst->currentIndex();
                map->update();
                render();
              });
    for (auto b : side->findChildren<QPushButton *>())
      if (b->text() == "刷新" || b->text() == "退出登录")
        b->setObjectName("secondary");
    // Only page actions should hug their labels. Navigation and login
    // buttons keep the widths of their respective panels.
    for (auto action : pages->findChildren<QPushButton *>()) {
      action->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
      action->setMinimumWidth(action == sendMessage ? 74 : 104);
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
      QTimer::singleShot(3500, this, [this, group] {
        int result =
            token.isEmpty() || fleet.size() != 3 || !grab().save("account.png");
        group->buttons().last()->click();
        result |= !schedule->isVisible() || schedule->columnCount() != 3 ||
                  !schedule->item(0, 0) || !grab().save("schedule.png");
        if (result || !schedule->item(4, 0)) {
          QCoreApplication::exit(1);
          return;
        }
        const int expected = schedule->item(4, 0)->data(Qt::UserRole).toInt();
        schedule->cellClicked(4, 0);
        result |= vehicle->currentIndex() != expected ||
                  pages->currentIndex() != 0 || slot->currentIndex() != 4;
        if (qEnvironmentVariableIsSet("MR_LAYOUT_CHECK")) {
          for (auto size : {QSize(1024, 650), QSize(1366, 768), QSize(2560, 1350)}) {
            resize(size);
            int i = 0;
            for (auto b : group->buttons()) {
              b->click();
              if (b->text() == "互助广场" ||
                  (b->text() == "我的预约" && shown.empty()))
                result |= message->isVisible() || detail->isVisible();
              auto current = pages->currentWidget();
              current->layout()->activate();
              QCoreApplication::sendPostedEvents(nullptr, QEvent::LayoutRequest);
              QPushButton *last = nullptr;
              for (auto action : current->findChildren<QPushButton *>()) {
                if (!action->isVisible()) continue;
                const QRect bounds(action->mapTo(this, QPoint()), action->size());
                result |= !rect().contains(bounds) ||
                          action->width() < action->sizeHint().width() ||
                          action->width() > 260;
                if (!last || action->x() > last->x()) last = action;
              }
              if (last && (current == suggestion->parentWidget() ||
                           current == inbox->parentWidget() ||
                           current == stats->parentWidget() ||
                           current == tickets->parentWidget())) {
                auto anchor = current == suggestion->parentWidget()
                                ? suggestion : current->findChild<QLabel *>("pageTitle");
                result |= !anchor || last->geometry().right() != current->rect().right() ||
                          qAbs(last->geometry().center().y() -
                               anchor->geometry().center().y()) > 1;
              }
              result |= !grab().save(
                  QString("page-%1-%2.png").arg(size.width()).arg(i++));
            }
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
          if (options.size()!=2) { QCoreApplication::exit(1); return; }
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
