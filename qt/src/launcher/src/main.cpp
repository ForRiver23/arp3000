// arp_launcher：产品进程的拉起与守护。读配置，按依赖顺序启动自启动进程，监听状态套接字，
// 直到收到 SIGINT、SIGTERM（或 Windows 服务的停止请求），然后逆序停止所有进程。
//
// 用法：
//   arp_launcher [--config 文件] [--check]
//   arp_launcher --install-service [--config 文件] [--service-name 名字]    注册 Windows
//   服务（需要管理员） arp_launcher --uninstall-service [--service-name 名字]                 注销
//   Windows 服务 arp_launcher --service [--config 文件] [--service-name 名字]
//   由服务控制管理器启动（Windows） arp_launcher --print-service-unit [--prefix 安装根] [--template
//   模板]  生成 systemd 单元（Linux）

#include <csignal>

#if defined(_WIN32)
#include <atomic>
#include <thread>
#endif

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QTextStream>
#include <QTimer>

#include "arp/core/cli.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/launcher/config.h"
#include "arp/launcher/launcher.h"
#include "arp/launcher/service.h"
#include "arp/launcher/status_server.h"

namespace {

// 信号处理函数只设标志，真正的停止在事件循环里做。
volatile std::sig_atomic_t g_stopRequested = 0;

void onStopSignal() { g_stopRequested = 1; }

QString textOption(const arp::core::Cli &cli, const char *name, const QString &fallback) {
    return cli.has(name) ? QString::fromStdString(cli.value(name)) : fallback;
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("arp_launcher"));

    arp::core::Cli cli("arp_launcher", "用法：arp_launcher [选项]");
    cli.addOption("config", true, "配置文件，缺省是安装根的 conf/launcher.ini");
    cli.addOption("check", false, "只检查配置，不启动进程");
    cli.addOption("install-service", false, "注册 Windows 服务（需要管理员权限）");
    cli.addOption("uninstall-service", false, "注销 Windows 服务");
    cli.addOption("service", false, "由服务控制管理器启动（Windows，内部用）");
    cli.addOption("service-name", true, "服务名，缺省 arp3000");
    cli.addOption("print-service-unit", false, "输出 systemd 单元文件（Linux）");
    cli.addOption("prefix", true, "安装根，缺省是 arp_launcher 上一级目录");
    cli.addOption("template", true,
                  "单元模板，缺省是安装根下的 share/arp3000/systemd/arp3000.service.in");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    QTextStream out(stdout);
    out.setCodec("UTF-8");
    QTextStream err(stderr);
    err.setCodec("UTF-8");

    const QString appDir = QCoreApplication::applicationDirPath();
    const QString installRoot =
        QDir::cleanPath(QDir(appDir).absoluteFilePath(QStringLiteral("..")));
    const QString serviceName =
        textOption(cli, "service-name", arp::launcher::defaultServiceName());
    const QString configPath = textOption(
        cli, "config", QDir(installRoot).absoluteFilePath(QStringLiteral("conf/launcher.ini")));

    // 服务注册与注销、单元输出：不需要读配置。
    if (cli.has("print-service-unit")) {
        const QString prefix = QDir::cleanPath(textOption(cli, "prefix", installRoot));
        const QString templatePath = textOption(cli, "template",
                                                QDir(prefix).absoluteFilePath(QStringLiteral(
                                                    "share/arp3000/systemd/arp3000.service.in")));
        QFile templateFile(templatePath);
        if (!templateFile.open(QIODevice::ReadOnly)) {
            err << "arp_launcher: 找不到单元模板 " << templatePath << "\n";
            err.flush();
            return arp::core::kExitFailure;
        }
        const QString text = QString::fromUtf8(templateFile.readAll());
        out << arp::launcher::renderServiceUnit(text, prefix, serviceName);
        out.flush();
        return arp::core::kExitOk;
    }
    if (cli.has("install-service") || cli.has("uninstall-service")) {
        QString error;
        bool ok = false;
        if (cli.has("install-service")) {
            const QString imagePath = arp::launcher::serviceImagePath(
                QCoreApplication::applicationFilePath(), QFileInfo(configPath).absoluteFilePath());
            ok = arp::launcher::installWindowsService(
                serviceName, imagePath, QStringLiteral("arp3000 进程守护（%1）").arg(serviceName),
                &error);
            if (ok) {
                out << QStringLiteral("已注册服务 %1，启动类型为自动。ImagePath：%2\n")
                           .arg(serviceName, imagePath);
            }
        } else {
            ok = arp::launcher::uninstallWindowsService(serviceName, &error);
            if (ok) {
                out << QStringLiteral("已注销服务 %1\n").arg(serviceName);
            }
        }
        if (!ok) {
            err << "arp_launcher: " << error << "\n";
            err.flush();
            return arp::core::kExitFailure;
        }
        out.flush();
        return arp::core::kExitOk;
    }
#if !defined(_WIN32)
    if (cli.has("service")) {
        err << "arp_launcher: --service 只在 Windows 上使用；Linux 上用 systemd，见 "
               "--print-service-unit\n";
        err.flush();
        return arp::core::kExitUsage;
    }
#endif

    const QStringList searchDirs = QStringList() << appDir;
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
            const bool missing =
                !spec.module.isEmpty()
                    ? (arp::launcher::resolveProgram(arp::launcher::serviceHostProgram(), searchDirs)
                           .isEmpty() ||
                       arp::launcher::resolveModule(spec.module, searchDirs).isEmpty())
                    : arp::launcher::resolveProgram(spec.program, searchDirs).isEmpty();
            if (spec.autostart && spec.optional && missing) {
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

#if defined(_WIN32)
    // 服务模式：服务控制分派阻塞，放在工作线程里；主线程的事件循环跑 launcher。
    std::atomic<bool> dispatcherFailed(false);
    QString dispatcherError;
    std::thread dispatcher;
    const bool asService = cli.has("service");
    if (asService) {
        dispatcher = std::thread([&dispatcherFailed, &dispatcherError, serviceName]() {
            QString startError;
            if (!arp::launcher::runServiceDispatcher(serviceName, &startError)) {
                dispatcherError = startError;
                dispatcherFailed = true;
            }
        });
    }
#endif

    arp::core::installStopHandler(&onStopSignal);
    int resultCode = arp::core::kExitOk;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, [&]() {
        bool stop = g_stopRequested != 0;
#if defined(_WIN32)
        stop = stop || arp::launcher::serviceStopRequested();
        if (dispatcherFailed.load()) {
            err << "arp_launcher: " << dispatcherError << "\n";
            err.flush();
            resultCode = arp::core::kExitFailure;
            stop = true;
        }
#endif
        if (stop) {
            launcher.stopAll();
            arp::launcher::serviceMarkFinished();
            app.quit();
        }
    });
    poll.start(200);

    out << QStringLiteral("arp_launcher 已启动，状态套接字 %1\n").arg(config.statusName);
    out.flush();
    const int loopResult = app.exec();
#if defined(_WIN32)
    arp::launcher::serviceMarkFinished();
    if (dispatcher.joinable()) {
        dispatcher.join();
    }
#endif
    return resultCode != arp::core::kExitOk ? resultCode : loopResult;
}
