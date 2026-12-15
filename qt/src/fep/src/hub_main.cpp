// arp_mod_fep_hub：中心服务器侧多前置双网汇聚服务插件。
// 命令行参数：
//   --instance <实例名>     中心实时库实例名（必填）
//   --node-name <节点名>    本中心节点名称（可选，用于状态展示）
//   --bind-a <地址>         A 网监听地址（默认 0.0.0.0）
//   --port-a <端口>         A 网监听端口（默认 29100，0 为自动分配）
//   --bind-b <地址>         B 网监听地址（默认 0.0.0.0）
//   --port-b <端口>         B 网监听端口（默认 29101，0 为关闭 B 网或用 --disable-b）
//   --disable-b             仅启用 A 网监听
//   --ctl-name <通道名>     本机管理套接字名（默认 arp3000.<实例名>.fep_hub）
//   --run-for-ms <毫秒>     运行指定毫秒后退出（0 为常驻，默认 0）

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/fep/hub_service.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>

#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

const char kProgramName[] = "arp_fep_hub";
volatile std::sig_atomic_t g_stopRequested = 0;

void onStopSignal()
{
    g_stopRequested = 1;
}

void printUtf8(FILE* stream, const QString& text)
{
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

void printError(const QString& text)
{
    printUtf8(stderr, QString::fromLatin1(kProgramName) + QStringLiteral(": ") + text +
                          QStringLiteral("\n"));
}

bool parsePort(const QString& text, quint16* out)
{
    bool ok = false;
    const int val = text.toInt(&ok);
    if (!ok || val < 0 || val > 65535) {
        return false;
    }
    *out = static_cast<quint16>(val);
    return true;
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    arp::core::Cli cli(kProgramName, "用法：arp_service --module arp_mod_fep_hub -- [选项]");
    cli.addOption("instance", true, "中心实时库实例名，必填。");
    cli.addOption("node-name", true, "本中心服务器节点名（供状态显示）。");
    cli.addOption("bind-a", true, "A 网监听地址，缺省监听全部网卡。");
    cli.addOption("port-a", true, "A 网监听端口，缺省 29100。");
    cli.addOption("bind-b", true, "B 网监听地址，缺省监听全部网卡。");
    cli.addOption("port-b", true, "B 网监听端口，缺省 29101。");
    cli.addOption("disable-b", false, "停用 B 网监听，仅开 A 网。");
    cli.addOption("ctl-name", true, "本机管理套接字名，缺省 arp3000.<实例名>.fep_hub。");
    cli.addOption("run-for-ms", true, "运行指定毫秒后退出，0 为常驻，缺省 0。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    arp::fep::HubConfig cfg;
    cfg.instanceName = QString::fromStdString(cli.value("instance"));
    if (cfg.instanceName.isEmpty()) {
        printError(QStringLiteral("--instance 必填"));
        return arp::core::kExitUsage;
    }
    cfg.serverNodeName = QString::fromStdString(cli.value("node-name"));
    cfg.listenAddressA = QString::fromStdString(cli.value("bind-a"));
    cfg.listenAddressB = QString::fromStdString(cli.value("bind-b"));
    cfg.enablePlaneB = !cli.has("disable-b");

    if (cli.has("port-a") &&
        !parsePort(QString::fromStdString(cli.value("port-a")), &cfg.portA)) {
        printError(QStringLiteral("--port-a 需要 0~65535 的整数"));
        return arp::core::kExitUsage;
    }
    if (cli.has("port-b") &&
        !parsePort(QString::fromStdString(cli.value("port-b")), &cfg.portB)) {
        printError(QStringLiteral("--port-b 需要 0~65535 的整数"));
        return arp::core::kExitUsage;
    }
    if (cli.has("ctl-name")) {
        cfg.controlSocketName = QString::fromStdString(cli.value("ctl-name"));
    }

    qint64 runForMs = 0;
    if (cli.has("run-for-ms")) {
        bool ok = false;
        runForMs = QString::fromStdString(cli.value("run-for-ms")).toLongLong(&ok);
        if (!ok || runForMs < 0) {
            printError(QStringLiteral("--run-for-ms 需要不小于 0 的整数"));
            return arp::core::kExitUsage;
        }
    }

    arp::fep::HubService hub;
    QString err;
    if (!hub.start(cfg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    g_stopRequested = 0;
    arp::core::installStopHandler(&onStopSignal);
    QTimer stopPoll;
    QObject::connect(&stopPoll, &QTimer::timeout, [&app]() {
        if (g_stopRequested != 0) {
            app.quit();
        }
    });
    stopPoll.start(200);

    printUtf8(stdout, QStringLiteral("ARP_READY\n"));
    if (runForMs > 0) {
        QTimer::singleShot(static_cast<int>(runForMs), &app, SLOT(quit()));
    }
    const int rc = app.exec();
    hub.stop();
    return rc;
}
