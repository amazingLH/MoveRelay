#pragma once
#include "campus.h"
#include "planner.h"
#include "theme.h"
#include <QWebSocket>
#include <QtNetwork>
#include <QtWidgets>
class Desk : public QWidget {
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
  QComboBox *src, *dst, *date, *slot, *duration, *people, *alt, *filter;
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
        status->setText(r["error"].toString(reply->errorString()));
        return;
      }
      done(r);
    });
  }
  void reset() {
    ledger = A{};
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
      labels << QString("#%1  %2–%3   %4 → %5   %6   助搬 %7/%8")
                    .arg(id, timeAt(s), timeAt(s + n),
                         places()[j["from"].toInt()], places()[j["to"].toInt()],
                         j["state"].toString())
                    .arg(j["count"].toInt())
                    .arg(j["limit"].toInt());
      shown.append(j);
    }
    model.setStringList(labels);
    if (keep >= 0)
      orders->setCurrentIndex(model.index(keep));
    else
      selected.clear();
    stats->setPlainText(
        QString("当日有效记录   %1      已完成   %2      候补   %3\n\n")
            .arg(active.size())
            .arg(finished)
            .arg(waiting));
    for (auto c : fleet)
      stats->append(QString("车辆 %1    %2    %3")
                        .arg(c.toArray()[0].toInt())
                        .arg(places().value(c.toArray()[2].toInt() - 1),
                             c.toArray()[1].toString()));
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
        if (score < best) {
          best = score;
          why = QString("推荐 %1 · %2 号车   取车 %3 m   等待 %4 分钟   负载 "
                        "+%5   接力 −%6   总分 %7（越低越好）")
                    .arg(timeAt(s))
                    .arg(c)
                    .arg(distance)
                    .arg(wait)
                    .arg(used * 5)
                    .arg(bonus)
                    .arg(score);
        }
      }
    }
    suggestion->setText(nearest < 0 ? "没有合适的连续时段，可尝试候补或更换日期"
                                    : why + "\n最近空闲 " + timeAt(nearest) +
                                          "   ·   以提交时服务端分配为准");
  }
  O form() {
    return {{"from", src->currentIndex()},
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
      return;
    if (!suffix.isEmpty() && selected.isEmpty()) {
      status->setText("请先选择订单");
      return;
    }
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
          status->setText("操作成功   #" + r["orderId"].toString() + "   " +
                          r["state"].toString());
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

public:
  Desk() {
    base =
        qEnvironmentVariable("MOVERELAY_API", "http://127.0.0.1:8080/api/v1");
    QUrl url(base);
    if (url.scheme() != "https" && url.host() != "127.0.0.1")
      base = "http://127.0.0.1:8080/api/v1";
    setWindowTitle("MoveRelay   /   校园服务");
    setObjectName("app");
    setStyleSheet(ui::theme);
    resize(1120, 760);
    auto root = new QVBoxLayout(this);
    root->setContentsMargins(24, 20, 24, 18);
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
    top->addWidget(summary);
    top->addStretch();
    btn(top, "离线演示", [] {
      QProcess::startDetached(QCoreApplication::applicationFilePath(),
                              QStringList{"--demo"});
    });
    auth = new QWidget;
    root->addWidget(auth, 1);
    auto authBox = new QVBoxLayout(auth);
    authBox->addStretch();
    auto loginPanel = new QFrame;
    loginPanel->setObjectName("panel");
    loginPanel->setFixedWidth(420);
    authBox->addWidget(loginPanel, 0, Qt::AlignCenter);
    auto fields = new QVBoxLayout(loginPanel);
    fields->setContentsMargins(28, 26, 28, 26);
    fields->setSpacing(16);
    fields->addWidget(
        new QLabel("<h2>登录搬搭子</h2>使用校园服务账号预约、接单与交接"));
    login = new QLineEdit;
    password = new QLineEdit;
    login->setPlaceholderText("账号");
    password->setPlaceholderText("密码");
    password->setEchoMode(QLineEdit::Password);
    for (auto w : {login, password}) {
      fields->addWidget(w);
      w->setMinimumHeight(38);
    }
    auto role = new QComboBox;
    role->addItems({"学生", "志愿者"});
    fields->addWidget(role);
    auto sign = [=](bool reg) {
      if (pending)
        return;
      api(reg ? "/users" : "/sessions",
          {{"loginName", login->text()},
           {"displayName", login->text()},
           {"password", password->text()},
           {"role", role->currentIndex() ? "volunteer" : "student"}},
          [=](O r) {
            if (reg) {
              status->setText("注册成功，请登录");
              return;
            }
            token = r["token"].toString();
            if (token.isEmpty())
              return;
            password->clear();
            auth->hide();
            panel->show();
            reconnect();
            status->setText("已登录");
            refresh();
          });
    };
    auto buttons = row(fields);
    btn(buttons, "注册", [=] { sign(true); });
    btn(buttons, "登录", [=] { sign(false); })->setObjectName("primary");
    connect(password, &QLineEdit::returnPressed, this, [=] { sign(false); });
    authBox->addStretch();
    panel = new QWidget;
    root->addWidget(panel, 1);
    auto layout = new QHBoxLayout(panel);
    auto side = new QFrame;
    side->setObjectName("side");
    side->setFixedWidth(172);
    layout->addWidget(side);
    auto nav = new QVBoxLayout(side);
    pages = new QStackedWidget;
    layout->addWidget(pages, 1);
    date = new ui::Select;
    for (int i = 0; i < 8; i++) {
      auto d = QDate::currentDate().addDays(i);
      date->addItem(d.toString("MM/dd ddd"), d.toString(Qt::ISODate));
    }
    date->setCurrentIndex(1);
    nav->addWidget(date);
    auto group = new QButtonGroup(this);
    auto page = [=](QString label) {
      auto w = new QWidget;
      auto col = new QVBoxLayout(w);
      int index = pages->addWidget(w);
      auto b = btn(nav, label, [=] { pages->setCurrentIndex(index); });
      b->setCheckable(true);
      b->setObjectName("nav");
      group->addButton(b);
      if (index == 0)
        b->setChecked(true);
      col->addWidget(new QLabel("<h2>" + label + "</h2>"));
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
    routes->addWidget(src);
    routes->addWidget(new QLabel("→"));
    routes->addWidget(dst);
    auto avoid = new QCheckBox("避开台阶");
    avoid->setChecked(true);
    routes->addWidget(avoid);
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
    for (auto w : {slot, duration, people, alt})
      line->addWidget(w);
    confirm = new QCheckBox("补位后限时确认");
    line->addWidget(confirm);
    note = new QLineEdit;
    note->setPlaceholderText("楼栋与集合说明，仅订单成员及管理员可查");
    note->setMaxLength(160);
    note->setMinimumHeight(34);
    reserve->addWidget(note);
    suggestion = new QLabel;
    suggestion->setWordWrap(true);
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
    auto list = page("订单与互助");
    filter = new ui::Select;
    filter->addItems({"我的订单与助搬", "可加入的助搬"});
    list->addWidget(filter);
    orders = new QListView;
    orders->setModel(&model);
    list->addWidget(orders);
    connect(orders, &QListView::clicked, this, [this](QModelIndex i) {
      selected = QString::number(shown.at(i.row()).toObject()["id"].toInt());
      detail->clear();
      if (!filter->currentIndex())
        showDetail();
    });
    auto controls = row(list);
    for (auto pair :
         QStringList{"确认补位/confirm", "取车/pickup", "归还/return",
                     "核实接力/handoff", "取消/cancel", "加入/helpers"})
      btn(controls, pair.section('/', 0, 0),
          [=] { action("/" + pair.section('/', 1)); });
    auto verify = row(list);
    btn(verify, "生成取还码", [this] {
      if (!selected.isEmpty())
        api("/orders/" + selected + "/pass", {}, [this](O r) {
          QMessageBox::information(this, "两分钟有效", r["code"].toString());
        });
    });
    for (QString op : QStringList{"pickup", "return"})
      btn(verify, op == "pickup" ? "凭码取车" : "凭码归还", [this, op] {
        auto code = QInputDialog::getText(this, "核验", "输入本单一次性码");
        if (!code.isEmpty())
          action("/" + op, {{"code", code}});
      });
    auto tools = row(list);
    btn(tools, "退出助搬", [this] { action("/helpers", {}, "DELETE"); });
    btn(tools, "按预约页表单改期", [this] {
      if (QMessageBox::question(this, "改期",
                                "使用路线与预约页当前设置改期？") ==
          QMessageBox::Yes)
        action("/reschedule", form());
    });
    btn(tools, "互评", [this] {
      int id = QInputDialog::getInt(this, "互评", "对方成员编号", 1, 1);
      int n = QInputDialog::getInt(this, "互评", "评分", 5, 1, 5);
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
        status->setText("无法写入");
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
      status->setText(file.commit() ? "已导出" : "写入失败");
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
    nav->addStretch();
    btn(nav, "刷新", [this] { refresh(); });
    btn(nav, "退出登录", [this] {
      api(
          "/sessions/current", {},
          [this](O) {
            reset();
            status->setText("已退出");
          },
          "DELETE");
    });
    for (auto box : {src, dst, slot, duration, date, filter})
      connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              [this] {
                map->a = src->currentIndex();
                map->b = dst->currentIndex();
                map->update();
                render();
              });
    status = new QLabel(base);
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
      QTimer::singleShot(3500, this, [this] {
        int result =
            token.isEmpty() || fleet.size() != 3 || !grab().save("account.png");
        QCoreApplication::exit(result);
      });
    }
  }
};
