#include "assistant/companion.h"
#include "desktop/desk.h"
#include "desktop/theme.h"
#include "domain/planner.h"
#include <QtNetwork>
#include <QtWidgets>
static QString serviceScript() {
  QDir dir(QCoreApplication::applicationDirPath());
  for (int i = 0; i < 7; ++i) {
    for (auto rel : {"local_service.py", "MoveRelay/local_service.py"}) {
      QFileInfo f(dir.filePath(rel));
      if (!f.exists())
        continue;
#ifdef MR_IDE
      if (f.dir().exists("MoveRelay.pro"))
        return f.absoluteFilePath();
#else
      if (f.absolutePath() == QCoreApplication::applicationDirPath() ||
          (i == 2 && f.dir().exists("MoveRelay.pro")))
        return f.absoluteFilePath();
#endif
    }
    if (!dir.cdUp())
      break;
  }
  return {};
}

int main(int argc, char **argv) {
  QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
  QApplication::setAttribute(Qt::AA_DisableWindowContextHelpButton);
  QApplication app(argc, argv);
  QFont baseFont("Microsoft YaHei UI");
  baseFont.setPixelSize(15);
  baseFont.setHintingPreference(QFont::PreferNoHinting);
  baseFont.setStyleStrategy(QFont::PreferAntialias);
  app.setFont(baseFont);
  app.setStyle(new ux::Style);
  const bool verify = app.arguments().contains("--startup-check");
  const bool remote = qEnvironmentVariableIsSet("MOVERELAY_API") ||
                      app.arguments().contains("--online");
  const bool screenshot = app.arguments().contains("--online-shot");
  const bool test = app.arguments().contains("--test-ui");
  if (!remote)
    qputenv("MR_SCOPE", "campus-local");
  Desk desk;
  if (verify || test || screenshot)
    desk.setAttribute(Qt::WA_DontShowOnScreen);
  QProcess service;
  QString failure;
  bool quitting = false;
  auto fail = [&](QString reason) {
    desk.disconnected(reason);
    if (verify)
      QTimer::singleShot(0, &app, [&] { app.exit(12); });
  };
  auto start = [&] {
    if (service.state() != QProcess::NotRunning)
      return;
    const auto script = serviceScript();
    if (script.isEmpty()) {
      fail("找不到 local_service.py，请检查安装目录。");
      return;
    }
    if (!QFileInfo(script).dir().exists("TRAE_Agent_BG/.env")) {
      fail("首次使用请运行本目录下的 "
           "TRAE_Agent_BG/start.cmd，完成后点重新连接。");
      return;
    }
    QStringList args{script};
#ifdef MR_IDE
    args << "--ide";
#else
    args << "--backend"
         << QCoreApplication::applicationDirPath() + "/relayd_pg.exe";
#endif
    auto env = QProcessEnvironment::systemEnvironment();
    env.remove("DASHSCOPE_API_KEY");
    service.setProcessEnvironment(env);
    service.setWorkingDirectory(QFileInfo(script).absolutePath());
    service.setStandardErrorFile(QProcess::nullDevice());
    failure = "未能启动校园服务，请检查 Python 和本机配置。";
    desk.connecting("正在连接校园服务…");
    service.start("python", args);
  };
  QObject::connect(&service, &QProcess::readyReadStandardOutput, &desk, [&] {
    while (service.canReadLine()) {
      const auto row = QJsonDocument::fromJson(service.readLine()).object();
      const auto stage = row["stage"].toString();
      if (stage == "database") {
        failure =
            "无法连接数据库，请启动 Docker Desktop 和 trae_agent_bg 后重试。";
        desk.connecting("正在连接校园数据库…");
      } else if (stage == "build") {
        failure = "服务端构建失败，请检查 CMake、MSVC 和 PostgreSQL 开发环境。";
#ifdef MR_IDE
        desk.connecting("正在检查依赖并编译 C++ 服务端，首次运行可能稍久…");
#else
        desk.connecting("正在加载本地服务端…");
#endif
      } else if (stage == "starting") {
        failure = "校园服务启动失败，请检查数据库连接和服务端文件。";
        desk.connecting("正在检查预约与车辆服务…");
      } else if (stage == "ready") {
        int http = row["http"].toInt(), ws = row["ws"].toInt();
        if (http < 1 || http > 65535 || ws < 1 || ws > 65535)
          continue;
        failure = "校园服务已断开，请重新连接并登录。";
        desk.connected(http, ws);
        if (verify)
          QTimer::singleShot(150, &desk, [&] {
            bool ok =
                desk.canSignIn() &&
                !desk.windowFlags().testFlag(Qt::WindowContextHelpButtonHint) &&
                desk.grab().save("login.png");
            app.exit(ok ? 0 : 13);
          });
      }
    }
  });
  QObject::connect(
      &service, &QProcess::errorOccurred, &desk, [&](QProcess::ProcessError e) {
        if (!quitting && e == QProcess::FailedToStart)
          fail("无法运行 Python，请检查 Python 3 是否在 PATH 中。");
      });
  QObject::connect(
      &service, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
      &desk, [&](int, QProcess::ExitStatus) {
        if (!quitting)
          fail(failure);
      });
  desk.retryConnection = start;
  if (!remote) {
    desk.connecting("正在连接校园服务…");
    QTimer::singleShot(0, &desk, start);
  }
  desk.resize(desk.size().boundedTo(
      QGuiApplication::primaryScreen()->availableGeometry().size() -
      QSize(20, 48)));
  desk.show();
  if (screenshot && !verify)
    QTimer::singleShot(
        400, &desk, [&] { app.exit(desk.grab().save("login.png") ? 0 : 1); });
  if (verify)
    QTimer::singleShot(180000, &app, [&] { app.exit(14); });
  auto result = app.exec();
  quitting = true;
  if (service.state() != QProcess::NotRunning) {
    service.closeWriteChannel();
    service.waitForFinished(2000);
  }
  return result;
}
