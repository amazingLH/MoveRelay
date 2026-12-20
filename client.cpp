#include "desk.h"
#include "planner.h"
#include "theme.h"
#include <QtNetwork>
#include <QtWidgets>
static QString uuid() {
  return QUuid::createUuid().toString(QUuid::WithoutBraces);
}
class Window : public QWidget {
  QTcpSocket socket;
  QProcess sandbox;
  quint16 port = 37841;
  bool demo, shot, launched = false, ready = false;
  int attempts = 0, stage = 0;
  QString dir =
      QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
  QString binary = QCoreApplication::applicationDirPath() + "/relayd";
  QSettings settings{"MoveRelay", "Profiles"};
  QStackedWidget tabs;
  QPushButton *submit = nullptr;
  ui::Select profile, day, source, dest, slot, duration;
  QCheckBox need{"希望有人帮搬"};
  QLabel status, tip;
  QVector<QLabel *> cards;

  QTableWidget board;
  QListWidget log;
  QTextBrowser review;
  QVector<QListWidget *> lists;
  A jobs;
  QTimer retry;
  QString token() {
    QString key = "user" + QString::number(profile.currentIndex());
    if (!settings.contains(key))
      settings.setValue(key, uuid());
    return settings.value(key).toString();
  }
  void send(O r) {
    r["key"] = uuid();
    socket.write(QJsonDocument(r).toJson(QJsonDocument::Compact) + "\n");
  }
  O request() {
    return {{"op", "book"},
            {"from", source.currentIndex()},
            {"to", dest.currentIndex()},
            {"date", day.currentData().toString()},
            {"slot", slot.currentIndex()},
            {"durationSlots", duration.currentIndex() + 1},
            {"need", need.isChecked()}};
  }
  void refresh() {
    auto date = day.currentData().toString();
    for (auto l : lists)
      l->clear();
    board.clearContents();
    int total = 0, wait = 0, wanted = 0, relay = 0;
    O grid[20][3];
    for (auto v : jobs) {
      O j = v.toObject();
      if (j["date"] != date || j["state"] == "取消")
        continue;
      int c = j["cart"].toInt(), s = j["slot"].toInt(), end = endSlot(j);
      if (c < 0 || c > 3 || s < 0 || end > 20)
        continue;
      if (c) {
        for (int k = s; k < end; k++)
          grid[k][c - 1] = j;
        total++;
      } else
        wait++;
      bool open =
          j["need"].toBool() && !j["matched"].toBool() && j["state"] == "预约";
      if (open)
        wanted++;
      QString text = label(j) +
                     (c ? QString("     ·     %1 号车     ·     ").arg(c)
                        : "     ·     ") +
                     j["state"].toString() +
                     (open                    ? "     /   待助搬"
                      : j["matched"].toBool() ? "     /   已结伴"
                                              : "");
      auto add = [&](int i) {
        auto it = new QListWidgetItem(text, lists[i]);
        it->setData(Qt::UserRole, j["id"].toInt());
      };
      if (j["mine"].toBool())
        add(0);
      if ((open && !j["mine"].toBool()) || j["helping"].toBool())
        add(1);
    }
    for (int k = 0; k < lists.size(); k++)
      if (!lists[k]->count()) {
        auto empty =
            new QListWidgetItem(k ? "当天暂无可参与的助搬请求"
                                  : "当天暂无预约，前往用车时刻表选择时段",
                                lists[k]);
        empty->setFlags(Qt::NoItemFlags);
      }
    for (int i = 0; i < 20; i++) {
      auto time = new QTableWidgetItem(timeAt(i) + " – " + timeAt(i + 1));
      time->setTextAlignment(Qt::AlignCenter);
      bool selected = i >= slot.currentIndex() &&
                      i < slot.currentIndex() + duration.currentIndex() + 1;
      time->setBackground(QColor(selected ? "#295ed7" : "#f7f9fc"));
      time->setForeground(QColor(selected ? "#ffffff" : "#415672"));
      board.setItem(i, 0, time);
      for (int c = 0; c < 3; c++) {
        auto j = grid[i][c];
        bool linked = !j.empty() && i > 0 && !grid[i - 1][c].empty() &&
                      grid[i - 1][c]["id"] != j["id"] &&
                      grid[i - 1][c]["to"] == j["from"];
        bool continued = !j.empty() && i > 0 && !grid[i - 1][c].empty() &&
                         grid[i - 1][c]["id"] == j["id"];
        if (linked)
          relay++;
        bool past = QDateTime(QDate::fromString(date, Qt::ISODate),
                              QTime(8, 0).addSecs(i * 1800)) <=
                    QDateTime::currentDateTime();
        QString t = j.empty()
                        ? (past ? "已过期" : "＋   可约")
                        : places()[j["from"].toInt()] + " → " +
                              places()[j["to"].toInt()] +
                              (linked      ? "  · 接力"
                               : continued ? "  · 连续用车"
                                           : "  · " + j["state"].toString());
        auto it = new QTableWidgetItem(t);
        it->setTextAlignment(Qt::AlignCenter);
        it->setBackground(QColor(j.empty() ? (selected ? "#edf3ff"
                                              : i % 2  ? "#fafcfe"
                                                       : "#ffffff")
                                 : linked  ? "#dcf6eb"
                                           : "#eaf0ff"));
        it->setForeground(QColor(j.empty() ? "#70859a"
                                 : linked  ? "#00694e"
                                           : "#294baf"));
        if (!j.empty())
          it->setToolTip(label(j) + "  " + j["state"].toString());
        board.setItem(i, c + 1, it);
      }
    }
    int values[] = {total, relay, wanted, wait};
    for (int i = 0; i < 4; i++)
      cards[i]->setText(
          QStringList{"已分配车次", "可原地交接", "等待助搬", "正在候补"}[i] +
          "<br><b style='font-size:26px;color:#173655'>" +
          QString::number(values[i]) + "</b>");
    O r = request();
    int c = choose(jobs, r);
    QString msg = c > 0 ? QString("预计分配 %1 号车").arg(c)
                        : "该时段已满，提交后进入候补";
    if (source.currentIndex() == dest.currentIndex())
      msg = "请更换目的地";
    else if (c < 0) {
      for (int d = 1; d < 20; d++) {
        int k = slot.currentIndex() + d;
        if (k + duration.currentIndex() + 1 > 20)
          break;
        r["slot"] = k;
        if (choose(jobs, r) > 0) {
          msg += "    ·    最近空闲 " + timeAt(k);
          break;
        }
      }
    }
    bool withinDay = slot.currentIndex() + duration.currentIndex() + 1 <= 20;
    bool valid = withinDay && source.currentIndex() != dest.currentIndex() &&
                 QDateTime(QDate::fromString(date, Qt::ISODate),
                           QTime(8, 0).addSecs(1800 * slot.currentIndex())) >
                     QDateTime::currentDateTime();
    submit->setEnabled(valid);
    submit->setText(c < 0 ? "加入候补" : "提交预约");
    if (!valid && source.currentIndex() != dest.currentIndex())
      msg = withinDay ? "该时段已过，请选择其他时段"
                      : "连续时长超出 18:00 营业时间";
    tip.setStyleSheet(valid && c > 0 ? "color:#12785e;font-size:13px"
                                     : "color:#ab5517;font-size:13px");
    tip.setText(msg);
    auto stats = plan::solve(jobs, date);
    QString html = QString("<h2>有多少趟可以原地交车？</h2><p>当日 %1 "
                           "个已分配订单 · 保留时段和路线，仅改变车号。</p>")
                       .arg(stats.count);
    auto bar = [&](QString name, int n) {
      html += "<p>" + name + "　<b>" + QString::number(n) +
              " 次</b>　<font color='#2563dc'>" + QString("▰").repeated(n) +
              "</font></p>";
    };
    if (stats.baselineFeasible)
      bar("按订单先后依次使用低车号", stats.baseline);
    else
      html += "<p>按订单先后依次使用低车号　<b>无法完整分配</b></p>";
    bar("实际排班", stats.actual);
    bar("全天重排的理论上限", stats.optimal);
    html += "<p>"
            "每个时段枚举三辆车的分配方式，动态规划累计相邻时段同车、同地点的交"
            "接次数。假设所有订单准时完成，不含跨地点运输成本。只读推演，不会更"
            "改预约。</p><h3>一种最优排法 · 订单编号</h3><table "
            "cellpadding='6'><tr><th>时间</th><th>01 号车</th><th>02 "
            "号车</th><th>03 号车</th></tr>";
    for (int t = 0; t < 20; t++) {
      auto row = stats.best[t];
      if (!row[0] && !row[1] && !row[2])
        continue;
      html += "<tr><td>" + timeAt(t) + "</td>";
      for (int id : row)
        html +=
            "<td>" + (id ? "#" + QString::number(id) : QString("—")) + "</td>";
      html += "</tr>";
    }
    review.setHtml(html + "</table>");
  }
  void connectHub() {
    if (socket.state() != QAbstractSocket::UnconnectedState)
      return;
    if (++attempts > 12) {
      retry.stop();
      status.setText("连接失败，请检查端口或重启");
      return;
    }
    socket.connectToHost(QHostAddress::LocalHost, port);
  }
  void receive() {
    while (socket.canReadLine()) {
      O r = QJsonDocument::fromJson(socket.readLine()).object();
      if (r.contains("error")) {
        if (shot)
          return QCoreApplication::exit(10 + stage);
        QMessageBox::information(this, "搬搭子", r["error"].toString());
        continue;
      }
      if (!r["jobs"].isArray())
        continue;
      ready = true;
      attempts = 0;
      retry.stop();
      tabs.setEnabled(true);
      status.setText(demo ? "●  模拟数据  /  关闭即清空"
                          : "●  本机在线  /  实时同步");
      jobs = r["jobs"].toArray();
      for (auto v : jobs) {
        auto j = v.toObject();
        auto d = j["date"].toString();
        if (j["state"] == "搬运中" && day.findData(d) < 0)
          day.addItem(d, d);
      }
      log.clear();
      for (auto line : r["log"].toArray())
        log.addItem(line.toString());
      refresh();
      if (shot)
        QTimer::singleShot(100, this, [this] {
          auto last = jobs.last().toObject();
          if (QCoreApplication::arguments().contains("--tour")) {
            auto frame = [this](int n, int page, QString comment) {
              findChild<QButtonGroup *>("navigation")->button(page)->click();
              layout()->activate();
              tabs.currentWidget()->layout()->activate();
              auto pix = grab();
              QPainter painter(&pix);
              painter.fillRect(0, height() - 59, width(), 59,
                               QColor("#102441"));
              painter.setPen(Qt::white);
              painter.setFont(QFont("Microsoft YaHei", 14));
              painter.drawText(QRect(15, height() - 58, width() - 30, 56),
                               Qt::AlignCenter,
                               QString("%1   /   ").arg(n + 1) + comment);
              painter.end();
              pix.save(QString("tour%1.png").arg(n, 2, 10, QChar('0')));
            };
            if (stage == 0) {
              frame(0, 0, "搬搭子    三辆推车，如何让大家少跑一趟？");
              frame(1, 6, "先看校园路线，推车模式自动绕开台阶");
              frame(2, 0, "明天 09:00 车辆已经约满，小林选择加入候补");
            }
            if (stage == 1)
              frame(3, 1, "小林进入候补队列，暂时没有占用车辆");
            if (stage == 2)
              frame(4, 1, "切换到阿禾，取消 09:00 的预约");
            if (stage == 3)
              frame(5, 3, "释放的车位自动转给排在首位的同学");
            if (stage == 4)
              frame(6, 1, "切回小林，原候补订单已经分配到车辆");
            if (stage == 5)
              frame(7, 1, "小林取车，订单进入搬运中");
            if (stage == 6) {
              frame(8, 1, "完成搬运后归还推车");
              frame(9, 2, "在互助广场查看另一时段的助搬请求");
            }
            if (stage == 7) {
              frame(10, 2, "加入第 3 单，一起从快递站搬到竹园宿舍");
              frame(11, 3, "从动态记录追踪取还和补位过程");
              frame(12, 4, "对比按车号分配、实际排班和全天最优排班");
              frame(13, 0, "绿色接力表示下一个人可以在上一趟终点取车");
            }
          }
          switch (stage++) {
          case 0:
            for (int k = 5; k >= 0; --k) {
              findChild<QButtonGroup *>("navigation")->button(k)->click();
              if (tabs.currentIndex() != k)
                return QCoreApplication::exit(9);
            }
            layout()->activate();
            if (jobs.size() != 9 || !grab().save("preview.png"))
              return QCoreApplication::exit(2);
            send(request());
            break;
          case 1:
            if (last["state"] != "候补")
              return QCoreApplication::exit(4);
            profile.setCurrentIndex(1);
            break;
          case 2:
            if (!jobs.at(3).toObject()["mine"].toBool())
              return QCoreApplication::exit(5);
            send({{"op", "cancel"}, {"id", 4}});
            break;
          case 3:
            profile.setCurrentIndex(0);
            break;
          case 4:
            if (last["state"] != "预约" || !last["mine"].toBool())
              return QCoreApplication::exit(6);
            send({{"op", "start"}, {"id", 10}});
            break;
          case 5:
            send({{"op", "finish"}, {"id", 10}});
            break;
          case 6:
            if (last["state"] != "完成")
              return QCoreApplication::exit(7);
            send({{"op", "help"}, {"id", 3}});
            break;
          case 7:
            QCoreApplication::exit(
                jobs.at(2).toObject()["helping"].toBool() ? 0 : 8);
            break;
          }
        });
    }
  }

public:
  Window(bool sandboxed, bool capture) : demo(sandboxed), shot(capture) {
    setWindowTitle("MoveRelay  /  搬搭子");
    resize(1180, 800);
    setObjectName("app");
    setStyleSheet(ui::theme);
    auto base = new QHBoxLayout(this);
    base->setContentsMargins(0, 0, 0, 0);
    base->setSpacing(0);
    auto side = new QFrame;
    side->setObjectName("side");
    side->setFixedWidth(205);
    base->addWidget(side);
    auto nav = new QVBoxLayout(side);
    nav->setContentsMargins(14, 28, 14, 24);
    nav->setSpacing(7);
    auto brand = new QLabel("  <b>MoveRelay</b>");
    brand->setObjectName("brand");
    nav->addWidget(brand);
    auto subline = new QLabel("   搬搭子  ·  校园搬运互助");
    subline->setObjectName("muted");
    nav->addWidget(subline);
    nav->addSpacing(28);
    auto group = new QButtonGroup(this);
    group->setObjectName("navigation");
    auto layout = new QVBoxLayout;
    base->addLayout(layout, 1);
    layout->setContentsMargins(24, 20, 24, 18);
    layout->setSpacing(16);
    auto row = [](QVBoxLayout *l) {
      auto b = new QHBoxLayout;
      l->addLayout(b);
      return b;
    };
    auto btn = [this](QHBoxLayout *b, QString name, auto fn) {
      auto p = new QPushButton(name);
      b->addWidget(p);
      connect(p, &QPushButton::clicked, this, fn);
      return p;
    };
    auto top = row(layout);
    auto heading = new QLabel;
    heading->setObjectName("pageTitle");
    heading->setMinimumWidth(138);
    top->addWidget(heading);
    top->addSpacing(12);
    top->addWidget(&day);
    status.setStyleSheet("color:#48708b;font-size:13px");
    top->addStretch();
    top->addWidget(&status);
    profile.addItems({"小林", "阿禾", "小舟", "小满", "阿青"});
    top->addWidget(&profile);
    if (!demo)
      btn(top, "体验示例", [] {
        QProcess::startDetached(QCoreApplication::applicationFilePath(),
                                QStringList{"--demo"});
      });
    auto header = row(layout);
    for (int i = 0; i < 8; i++) {
      auto d = QDate::currentDate().addDays(i);
      day.addItem((i == 0   ? "今天  "
                   : i == 1 ? "明天  "
                            : "") +
                      d.toString("MM/dd ddd"),
                  d.toString(Qt::ISODate));
    }
    day.setCurrentIndex(1);
    for (int i = 0; i < 4; i++) {
      auto panel = new QFrame;
      panel->setObjectName("panel");
      auto line = new QHBoxLayout(panel);
      line->setContentsMargins(16, 12, 14, 12);
      auto l = new QLabel;
      l->setStyleSheet("color:#61748e;font-size:13px");
      cards << l;
      line->addWidget(l, 1);
      auto icon = new QLabel;
      icon->setPixmap(ui::symbol(
          QVector<int>{6, 7, 2, 3}[i],
          QColor(QStringList{"#295cd5", "#068068", "#7852cf", "#b76518"}[i]),
          23));
      icon->setStyleSheet(
          "background:" +
          QStringList{"#eaf0ff", "#dff8ee", "#f1ebff", "#fff1de"}[i] +
          ";border-radius:12px");
      icon->setFixedSize(42, 42);
      icon->setAlignment(Qt::AlignCenter);
      line->addWidget(icon);
      header->addWidget(panel, 1);
    }
    layout->addWidget(&tabs, 1);
    auto page = [=](QString name) {
      auto w = new QWidget;
      int id = tabs.addWidget(w);
      auto button = new QPushButton("   " + name);
      button->setObjectName("nav");
      button->setCheckable(true);
      button->setIcon(ui::symbol(id, Qt::white));
      button->setIconSize(QSize(20, 20));
      button->setCursor(Qt::PointingHandCursor);
      group->addButton(button, id);
      nav->addWidget(button);
      connect(button, &QPushButton::clicked, this, [=] {
        tabs.setCurrentIndex(id);
        heading->setText(name);
      });
      if (!id)
        button->click();
      auto l = new QVBoxLayout(w);
      l->setContentsMargins(0, 0, 0, 0);
      l->setSpacing(12);
      return l;
    };
    auto home = page("用车时刻表");
    auto booking = new QFrame;
    booking->setObjectName("panel");
    home->addWidget(booking);
    auto inside = new QVBoxLayout(booking);
    inside->setContentsMargins(16, 12, 16, 10);
    auto form = row(inside);
    form->setSpacing(12);
    auto field = [&](QComboBox *combo, QString title) {
      auto column = new QVBoxLayout;
      auto caption = new QLabel(title);
      caption->setStyleSheet("color:#60738a;font-size:13px");
      column->addWidget(caption);
      column->addWidget(combo);
      form->addLayout(column, 1);
    };
    source.addItems(places());
    dest.addItems(places());
    dest.setCurrentIndex(1);
    for (int i = 0; i < 20; i++)
      slot.addItem(timeAt(i) + " – " + timeAt(i + 1));
    slot.setCurrentIndex(2);
    for (int i = 1; i <= 4; i++)
      duration.addItem(QString("%1 分钟").arg(i * 30));
    field(&source, "出发地");
    field(&dest, "目的地");
    field(&slot, "开始时段");
    field(&duration, "连续时长");
    form->addSpacing(8);
    form->addWidget(&need, 0, Qt::AlignBottom);
    need.setMinimumHeight(39);
    submit = btn(form, "提交预约", [this] {
      if (ready)
        send(request());
    });
    submit->setObjectName("primary");
    form->setAlignment(submit, Qt::AlignBottom);
    inside->addWidget(&tip);
    tip.setStyleSheet("color:#2356b7;padding:3px");
    board.setColumnCount(4);
    board.setRowCount(20);
    board.setHorizontalHeaderLabels(
        {"时段  /  30 分钟", "01   轻推车", "02   轻推车", "03   轻推车"});
    board.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    board.verticalHeader()->hide();
    board.verticalHeader()->setDefaultSectionSize(42);
    board.setEditTriggers(QAbstractItemView::NoEditTriggers);
    board.setShowGrid(false);
    board.setSelectionMode(QAbstractItemView::NoSelection);
    home->addWidget(&board);
    home->addWidget(new QLabel(
        "点击表格选时段   ·   蓝色为已分配，绿色表示与上一趟首尾相接   ·   "
        "系统自动选车，满额按提交顺序候补"));
    connect(&board, &QTableWidget::cellClicked, this,
            [this](int i, int) { slot.setCurrentIndex(i); });
    for (int i = 0; i < 2; i++) {
      auto l = page(i ? "互助广场" : "我的预约");
      l->addWidget(new QLabel(i ? "选择待助搬订单加入，切换身份可查看另一方状态"
                                  "。已结伴的任务可在开始前退出。"
                                : "选中订单后操作。演示允许提前取还车，同一辆车"
                                  "不能被两人同时取走。取消后自动递补。"));
      auto list = new QListWidget;
      list->setWordWrap(true);
      lists << list;
      l->addWidget(list);
      auto actions = row(l);
      auto action = [=](QString title, QString op) {
        btn(actions, title, [=] {
          if (list->currentItem() &&
              list->currentItem()->data(Qt::UserRole).isValid())
            send({{"op", op},
                  {"id", list->currentItem()->data(Qt::UserRole).toInt()}});
          else
            status.setText("请先选择一条记录");
        });
      };
      if (!i) {
        action("取车", "start");
        action("归还", "finish");
        action("取消预约 / 候补", "cancel");
        btn(actions, "改期为当前选择", [this, list] {
          if (!list->currentItem() ||
              !list->currentItem()->data(Qt::UserRole).isValid())
            return status.setText("请先选择一条记录");
          auto changed = request();
          changed["op"] = "reschedule";
          changed["id"] = list->currentItem()->data(Qt::UserRole).toInt();
          send(changed);
        });
      } else {
        action("我来帮忙", "help");
        action("退出助搬", "leave");
      }
    }
    auto timeline = page("动态记录");
    timeline->addWidget(new QLabel("全部日期  /  最近 80 条变更"));
    timeline->addWidget(&log);
    btn(row(timeline), "导出动态记录", [this] {
      auto p = QFileDialog::getSaveFileName(this, "保存记录", "MoveRelay.txt");
      if (p.isEmpty())
        return;
      QSaveFile f(p);
      if (f.open(QIODevice::WriteOnly)) {
        for (int i = 0; i < log.count(); i++)
          f.write(log.item(i)->text().toUtf8() + "\n");
        if (f.commit())
          return;
      }
      status.setText("导出失败");
    });
    page("调度复盘")->addWidget(&review);
    auto guide = page("使用指南");
    auto campus = page("校园路线");
    auto view = new Campus;
    campus->addWidget(
        new QLabel("依次点击出发地和目的地，路线将自动同步预约表单。"));
    campus->addWidget(view, 1);
    auto avoid = new QCheckBox("推车模式 · 避开台阶");
    avoid->setChecked(true);
    campus->addWidget(avoid);
    connect(avoid, &QCheckBox::toggled, view, [view](bool b) {
      view->avoid = b;
      view->update();
    });
    view->changed = [this](int a, int b) {
      source.setCurrentIndex(a);
      dest.setCurrentIndex(b);
    };
    auto online = new QPushButton("登录校园服务");
    nav->addWidget(online);
    connect(online, &QPushButton::clicked, this, [] {
      QProcess::startDetached(QCoreApplication::applicationFilePath(),
                              QStringList{"--online"});
    });
    nav->addStretch();
    auto foot = new QLabel("   08:00  –  18:00     /     每天");
    foot->setObjectName("muted");
    nav->addWidget(foot);
    auto info = new QTextBrowser;
    guide->addWidget(info);
    info->setHtml(
        "<h2>一个人搬宿舍，怎么少跑一趟？</"
        "h2><p>"
        "选择出发地、目的地与时段，勾选助搬后提交。在我的预约中取车、归还。</"
        "p><h3>体验示例</h3><p>① 明天 09:00 "
        "已满。用小林提交候补，切到阿禾取消同一时段的预约，再切回小林查看补位。"
        "</p><p>② "
        "在互助广场接单，切换身份检查同一时段不能重复接单或借车。</p><p>③ "
        "查看绿色接力车次。前一位的终点就是下一位的起点，双方可以原地交接。</"
        "p><h3>范围</"
        "h3><p>"
        "本机原型，五个身份仅用于体验。每单可选连续 30–120 分钟，地点为示意。"
        "改期在上方表单选择目标后，从我的预约提交；失败会保留原预约。系统提示交"
        "接"
        "机会，不验证实际到场。动态记录不含身份凭据。</p>");
    for (auto combo : {&day, &slot, &duration, &source, &dest})
      connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
              [this] { refresh(); });
    tabs.setEnabled(false);
    status.setText("连接本地服务…");
    connect(&socket, &QTcpSocket::connected, this,
            [this] { send({{"token", token()}}); });
    connect(&socket, &QTcpSocket::readyRead, this, [this] { receive(); });
    connect(&socket, &QTcpSocket::disconnected, this, [this] {
      ready = false;
      tabs.setEnabled(false);
      status.setText("正在重连…");
      retry.start();
    });
    connect(&profile, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
            [this] {
              socket.abort();
              attempts = 0;
              retry.start();
              connectHub();
            });
    retry.setInterval(500);
    connect(&retry, &QTimer::timeout, this, [this] {
      if (!demo && !launched &&
          socket.state() == QAbstractSocket::UnconnectedState) {
        launched = true;
        QDir().mkpath(dir);
        QProcess::startDetached(binary,
                                {dir + "/relay.sqlite", QString::number(port)});
      }
      connectHub();
    });
    if (demo) {
      QTcpServer probe;
      probe.listen(QHostAddress::LocalHost, 0);
      port = probe.serverPort();
      probe.close();
      QStringList args{":memory:", QString::number(port)};
      for (int i = 1; i <= 3; i++) {
        profile.blockSignals(true);
        profile.setCurrentIndex(i);
        args << token();
        profile.setCurrentIndex(0);
        profile.blockSignals(false);
      }
      sandbox.start(binary, args);
    }
    retry.start();
    connectHub();
  }
  ~Window() {
    socket.disconnect(this);
    socket.abort();
    if (demo) {
      sandbox.kill();
      sandbox.waitForFinished();
    }
  }
};
int main(int argc, char **argv) {
  QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
  QApplication app(argc, argv);
  app.setStyle("Fusion");
  if (app.arguments().contains("--online") ||
      app.arguments().contains("--online-shot")) {
    Desk desk;
    if (app.arguments().contains("--test-ui"))
      desk.setAttribute(Qt::WA_DontShowOnScreen);
    if (app.arguments().contains("--online-shot")) {
      desk.setAttribute(Qt::WA_DontShowOnScreen);
      QTimer::singleShot(
          400, [&] { app.exit(desk.grab().save("login.png") ? 0 : 1); });
    }
    desk.show();
    return app.exec();
  }
  bool shot =
      app.arguments().contains("--shot") || app.arguments().contains("--tour");
  Window w(shot || app.arguments().contains("--demo"), shot);
  if (shot)
    w.setAttribute(Qt::WA_DontShowOnScreen);
  w.show();
  if (shot)
    QTimer::singleShot(12000, [] { QCoreApplication::exit(3); });
  return app.exec();
}
