#pragma once
#include "assistant/companion.h"
#include "desktop/campus.h"
#include "desktop/theme.h"
#include "domain/planner.h"
#include <QWebSocket>
#include <QtNetwork>
#include <QtWidgets>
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
    O j;
    for (auto v : shown)
      if (QString::number(v.toObject()["id"].toInt()) == selected)
        j = v.toObject();
    bool mine = j["mine"].toBool(), help = j["helping"].toBool(),
         booked = j["state"] == "预约", taken = j["state"] == "搬运中",
         open = filter->currentIndex() == 1;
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
  QWidget *panel, *auth;
  QPushButton *admin;
  Campus *map;
  A jobs, shown, fleet, ledger;
  QPlainTextEdit *tickets;
  QPushButton *resolve;
  int pending = 0;
  int waitingCost = 3, walkCost = 1, relayBonus = 120;
  QString selected;
  using Done = std::function<void(O)>;
  void api(QString path, O body, Done done, QString method = "POST") {
    QNetworkRequest req{QUrl(base + path)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (!token.isEmpty())
      req.setRawHeader("Authorization", "Bearer " + token.toUtf8());
    req.setRawHeader(
        "Idempotency-Key",
        QUuid::createUuid().toString(QUuid::WithoutBraces).toLatin1());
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
      O r = QJsonDocument::fromJson(reply->readAll()).object();
      if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() ==
          401)
        reset();
      if (reply->error() != QNetworkReply::NoError || r.contains("error")) {
        feedback(r["error"].toString(reply->errorString()), true);
        return;
      }
      if (method != "GET" && path != "/users" && path != "/sessions" &&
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
    panel->hide();
    auth->show();
    admin->hide();
    tickets->clear();
    resolve->hide();
    jobs = A{};
    shown = A{};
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
    for (auto c : fleet)
      stats->append(QString("车辆 %1    %2    %3   %4")
                        .arg(c.toArray()[0].toInt())
                        .arg(places().value(c.toArray()[2].toInt() - 1),
                             c.toArray()[1].toString())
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
    status->setText(notice);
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
    status->setText("校园服务已连接");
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
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(22, 16, 22, 12);
    root->setSpacing(12);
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
    top->addWidget(new QLabel(
        "<b style='font-size:22px;color:#275dda'>MoveRelay</b>　校园服务"));
    summary = new QLabel;
    summary->setObjectName("serviceSummary");
    top->addWidget(summary);
    top->addStretch();
    auth = new QWidget;
    root->addWidget(auth, 1);
    auto authBox = new QHBoxLayout(auth);
    authBox->setSpacing(0);
    authBox->addStretch();
    {
      auto banner = new QLabel;
      banner->setFixedSize(318, 494);
      QPixmap art(636, 988);
      art.setDevicePixelRatio(2);
      art.fill(QColor("#112f58"));
      QPainter p(&art);
      p.setRenderHint(QPainter::Antialiasing);
      auto title = [&](int x, int y, int size, QString text, QColor color) {
        QFont f("Microsoft YaHei");
        f.setPixelSize(size);
        f.setBold(size >= 20);
        p.setFont(f);
        p.setPen(color);
        p.drawText(x, y, text);
      };
      title(30, 56, 22, "MoveRelay", Qt::white);
      title(28, 136, 40, "搬搭子", Qt::white);
      title(31, 174, 16, "校园搬运互助与推车调度平台", QColor("#bdd6fa"));
      p.setPen(QPen(QColor("#295080"), 2));
      for (int i = -4; i <= 7; i++) {
        p.drawLine(i * 68, 213, i * 68 + 120, 500);
        p.drawLine(i * 68, 500, i * 68 + 270, 213);
      }
      p.setPen(QPen(QColor("#6ee4c8"), 5, Qt::SolidLine, Qt::RoundCap,
                    Qt::RoundJoin));
      p.drawPolyline(QPolygon({{49, 416}, {105, 357}, {193, 357}, {255, 288}}));
      p.setBrush(QColor("#112f58"));
      p.drawEllipse(QPoint(49, 416), 8, 8);
      p.drawEllipse(QPoint(255, 288), 8, 8);
      p.drawPixmap(127, 290, 54, 54, ui::symbol(6, Qt::white, 54));
      title(29, 454, 14, "南门", Qt::white);
      title(227, 262, 14, "松园宿舍", Qt::white);
      p.end();
      banner->setPixmap(art);
      authBox->addWidget(banner, 0, Qt::AlignVCenter);
    }
    auto loginPanel = new QFrame;
    loginPanel->setFixedSize(442, 494);
    loginPanel->setStyleSheet(
        "QFrame#loginPanel{background:white;border:none;}");
    loginPanel->setObjectName("loginPanel");
    authBox->addWidget(loginPanel, 0, Qt::AlignVCenter);
    auto fields = new QVBoxLayout(loginPanel);
    fields->setContentsMargins(34, 48, 34, 54);
    fields->setSpacing(16);
    fields->addWidget(new QLabel(
        "<span "
        "style='font-size:23px;color:#164485'><b>欢迎使用搬搭子</b></"
        "span><br><br>预约推车，找到帮手，把车交给下一位同学。"));
    fields->itemAt(0)->widget()->setSizePolicy(QSizePolicy::Preferred,
                                               QSizePolicy::Maximum);
    fields->addSpacing(12);
    login = new QLineEdit;
    password = new QLineEdit;
    login->setPlaceholderText("账号");
    password->setPlaceholderText("密码");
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
      api(reg ? "/users" : "/sessions",
          {{"loginName", login->text()},
           {"displayName", login->text()},
           {"password", password->text()},
           {"role", role->currentIndex() ? "volunteer" : "student"}},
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
            panel->show();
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
    retryButton->hide();
    connect(password, &QLineEdit::returnPressed, this, [=] { sign(false); });
    authBox->addStretch();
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
    nav->setContentsMargins(12, 20, 12, 16);
    nav->setSpacing(5);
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
    nav->addSpacing(13);
    auto group = new QButtonGroup(this);
    auto page = [=](QString label) {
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
      col->addWidget(pageTitle);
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
    reserve->addWidget(suggestion);
    auto submit = row(reserve);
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
    for (auto pair : QStringList{
             "确认补位/confirm", "取车/pickup", "归还/return",
             "核实原地交接/handoff", "取消预约或退出候补/cancel",
             "我来帮忙/helpers", "撤销助搬/withdraw", "发布助搬/recruit"})
      choices[pair.section('/', 1)] =
          btn(controls, pair.section('/', 0, 0),
              [=] { action("/" + pair.section('/', 1)); });
    auto verify = row(list);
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
    btn(tools, "刷新详情", [this] { showDetail(); });
    detail = new QTextBrowser;
    list->addWidget(detail);
    auto chat = row(list);
    message = new QLineEdit;
    message->setPlaceholderText("给订单成员留言");
    chat->addWidget(message);
    btn(chat, "发送",
        [this] { action("/message", {{"message", message->text()}}); });
    auto notifications = page("通知中心");
    inbox = new QTextBrowser;
    notifications->addWidget(inbox);
    auto marker = new QLabel;
    marker->setVisible(false);
    notifications->addWidget(marker);
    auto reload = [=] {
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
    btn(notifications, "更新通知", reload);
    btn(notifications, "全部已读", [=] {
      if (!marker->text().isEmpty())
        api("/orders/" + marker->text() + "/read", {}, [=](O) { reload(); });
    });
    connect(pages, &QStackedWidget::currentChanged, this, [=](int i) {
      if (i == 2 && !token.isEmpty())
        reload();
    });
    auto fleetPage = page("车辆与统计");
    stats = new QTextBrowser;
    fleetPage->addWidget(stats);
    btn(fleetPage, "导出当日脱敏 CSV", [this] {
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
    admin = btn(fleetPage, "管理员 · 变更车辆状态", [this] {
      int id = QInputDialog::getInt(this, "车辆管理", "车号", 1, 1);
      auto state = QInputDialog::getItem(
          this, "状态", "选择状态",
          {"available", "inspection", "repair", "disabled"}, 0, false);
      if (!state.isEmpty())
        api("/orders/" + QString::number(id) + "/device", {{"status", state}},
            [this](O) { refresh(); });
    });
    auto repairs = page("报修与申诉");
    tickets = new QPlainTextEdit;
    tickets->setReadOnly(true);
    repairs->addWidget(tickets);
    auto ticketsRow = row(repairs);
    for (QString op : QStringList{"report", "appeal"})
      btn(ticketsRow, op == "report" ? "车辆报修" : "扣分申诉", [this, op] {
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
    resolve = btn(ticketsRow, "处理工单", [this] {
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
    schedule->setShowGrid(false);
    schedule->setSelectionMode(QAbstractItemView::NoSelection);
    for (int i = 0; i < 20; i++)
      schedule->setVerticalHeaderItem(i, new QTableWidgetItem(timeAt(i)));
    timetable->addWidget(schedule, 1);
    connect(schedule, &QTableWidget::cellClicked, this, [=](int r, int col) {
      auto cell = schedule->item(r, col);
      if (!cell || !(cell->flags() & Qt::ItemIsEnabled))
        return;
      slot->setCurrentIndex(r);
      vehicle->setCurrentIndex(cell->data(Qt::UserRole).toInt());
      duration->setCurrentIndex(0);
      firstPage->click();
      feedback("已选 " + timeAt(r) + "，请确认路线与时长后提交");
    });
    nav->addStretch();
    assistant = new Companion(
        this, nav, [this, group](QString v, int id, QString arg, bool ok) {
          if (token.isEmpty())
            return QString("请先登录");
          if (pending)
            return QString("服务正忙，请稍后再试");
          if (v == "库存") {
            auto query = availability::parse(arg, form()["date"].toString());
            auto when =
                QDate::fromString(query["date"].toString(), Qt::ISODate);
            if (!when.isValid() || when < QDate::currentDate() ||
                when > QDate::currentDate().addDays(7) ||
                query["begin"].toInt() < 0 || query["end"].toInt() > 20)
              return QString(
                  "请选择今天至七天后，08:00 至 18:00 的整点或半点。");
            api(
                "/slots?date=" + query["date"].toString(), {},
                [this, query](O data) {
                  assistant->result(
                      data.value("carts").isArray()
                          ? availability::answer(query, data["carts"].toArray())
                          : QString("服务返回的库存信息不完整。"));
                },
                "GET");
            return QString("正在查询校园库存…");
          }
          if (v == "推荐车辆")
            return suggestion->text();
          if (v.startsWith("查看") || v.startsWith("打开")) {
            for (auto b : group->buttons())
              if (v.contains(b->text()) ||
                  ((v.contains("广场") || v.contains("我的预约")) &&
                   b->text() == "订单与互助")) {
                b->click();
                filter->setCurrentIndex(v.contains("广场") ? 1 : 0);
                assistant->hide();
                return QString("已打开页面");
              }
            return QString("请使用左侧页面全名");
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
        schedule->cellClicked(4, 0);
        result |= pages->currentIndex() != 0 || slot->currentIndex() != 4;
        QCoreApplication::exit(result);
      });
    }
  }
};
