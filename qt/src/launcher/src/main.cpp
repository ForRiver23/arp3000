// arp_launcher：产品进程的拉起与守护。读配置，按依赖顺序启动自启动进程，监听状态套接字，
// 直到收到 SIGINT 或 SIGTERM，然后逆序停止所有进程。
//
// 用法：arp_launcher [--config 文件] [--check]
//   --check 只检查配置（文件、名字、依赖、程序），不启动进程。

#include <csignal>

#include <QCoreApplication>
#include <QDir>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/launcher/config.h"
#include "arp/launcher/launcher.h"
#include "arp/launcher/status_server.h"

namespace {

// 信号处理函数只设标志，真正的停止在事件循环里做。
volatile std::sig_atomic_t g_stopRequested = 0;

void onStopSignal(int) { g_stopRequested = 1; }

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_launcher"));

    arp::core::Cli cli("arp_launcher", "arp_launcher 开发版",
                       "用法：arp_launcher [--config 文件] [--check]");
    cli.addOption("config", true, "配置文件，缺省是安装目录的 conf/launcher.ini");
    cli.addOption("check", false, "只检查配置，不启动进程");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    QTextStream out(stdout);
    out.setCodec("UTF-8");
    QTextStream err(stderr);
    err.setCodec("UTF-8");

    const QString appDir = QCoreApplication::applicationDirPath();
    const QStringList searchDirs = QStringList() << appDir;
    QString configPath = QDir(appDir).absoluteFilePath(QStringLiteral("../conf/launcher.ini"));
    if (cli.has("config")) {
        configPath = QString::fromStdString(cli.value("config"));
    }

    arp::launcher::LauncherConfig config;
    QStringList problems;
    arp::launcher::loadConfig(configPath, &config, &problems);
    if (problems.isEmpty()) {
        problems += arp::launcher::checkConfig(config, searchDirs, true);
    }
    if (!problems.isEmpty()) {
        for (int i = 0; i < problems.size(); ++i) {
            err << "arp_launcher: " << problems.at(i) << "\n";
        }
        err.flush();
        return arp::core::kExitFailure;
    }

    if (cli.has("check")) {
        int autostartCount = 0;
        for (int i = 0; i < config.processes.size(); ++i) {
            if (config.processes.at(i).autostart) {
                ++autostartCount;
            }
        }
        out << QStringLiteral("配置正确：%1 个进程，%2 个自启动，配置文件 %3\n")
                   .arg(config.processes.size())
                   .arg(autostartCount)
                   .arg(configPath);
        for (int i = 0; i < config.processes.size(); ++i) {
            const arp::launcher::ProcessSpec &spec = config.processes.at(i);
            if (spec.autostart && spec.optional &&
                arp::launcher::resolveProgram(spec.program, searchDirs).isEmpty()) {
                out << QStringLiteral(
                           "提示：可选程序 %1 未安装，启动时标为 blocked，不影响其他进程\n")
                           .arg(spec.name);
            }
        }
        out.flush();
        return arp::core::kExitOk;
    }

    arp::launcher::Launcher launcher(config, searchDirs);
    arp::launcher::StatusServer status(&launcher);
    QString error;
    if (!status.listen(config.statusName, &error)) {
        err << "arp_launcher: 无法监听状态套接字 " << config.statusName << "：" << error << "\n";
        err.flush();
        return arp::core::kExitFailure;
    }
    if (!launcher.start(&error)) {
        err << "arp_launcher: " << error << "\n";
        err.flush();
        return arp::core::kExitFailure;
    }

    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, [&launcher, &app]() {
        if (g_stopRequested != 0) {
            launcher.stopAll();
            app.quit();
        }
    });
    poll.start(200);

    out << QStringLiteral("arp_launcher 已启动，状态套接字 %1\n").arg(config.statusName);
    out.flush();
    return app.exec();
}
