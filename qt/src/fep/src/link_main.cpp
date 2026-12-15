// arp_mod_fep_link：前置机侧无库双网桥接服务插件。
// 前置机零数据库、零 SQLite，仅凭 FepBundleStore（active.arpfep / previous.arpfep）与本机实时库运行。
// 命令行参数：
//   --instance <实例名>          前置本机实时库实例名（必填）
//   --bundle-dir <目录>          配置包原子存储目录（维护 active.arpfep 与 previous.arpfep）
//   --fep-bundle <文件>          初始配置包路径（当 --bundle-dir 尚无 active.arpfep 时自动导入）
//   --hub-a <host:port[,...]>    中心汇聚 A 网地址列表（支持逗号分隔主/备两台服务器）
//   --hub-b <host:port[,...]>    中心汇聚 B 网地址列表（与 --hub-a 一一对应）
//   --scan-ms <毫秒>             队列扫描周期（默认 50）
//   --reconcile-ms <毫秒>        全量断面周期对账间隔（默认 5000）
//   --run-for-ms <毫秒>          运行指定毫秒后退出（0 为常驻）

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/fep/link_service.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>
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

const char kProgramName[] = "arp_fep_link";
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

bool parseHostPort(const QString& spec, quint16 defaultPort, QString* hostOut, quint16* portOut)
{
    const QString trimmed = spec.trimmed();
    if (trimmed.isEmpty()) {
        *hostOut = QString();
        *portOut = 0;
        return true;
    }
    const int colon = trimmed.lastIndexOf(QLatin1Char(':'));
    if (colon < 0) {
        *hostOut = trimmed;
        *portOut = defaultPort;
        return true;
    }
    const QString host = trimmed.left(colon).trimmed();
    const QString portStr = trimmed.mid(colon + 1).trimmed();
    bool ok = false;
    const int p = portStr.toInt(&ok);
    if (host.isEmpty() || !ok || p <= 0 || p > 65535) {
        return false;
    }
    *hostOut = host;
    *portOut = static_cast<quint16>(p);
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

    arp::core::Cli cli(kProgramName, "用法：arp_service --module arp_mod_fep_link -- [选项]");
    cli.addOption("instance", true, "前置本机实时库实例名，必填。");
    cli.addOption("bundle-dir", true, "配置包存储目录（维护 active.arpfep / previous.arpfep）。");
    cli.addOption("fep-bundle", true, "初始配置包路径（.arpfep）。");
    cli.addOption("hub-a", true, "中心汇聚服务 A 网地址，格式 host:port（多台用逗号分隔）。");
    cli.addOption("hub-b", true, "中心汇聚服务 B 网地址，格式 host:port（多台用逗号分隔）。");
    cli.addOption("status-name", true, "本机只读状态通道名，缺省 arp3000.<实例名>.fep_link。");
    cli.addOption("scan-ms", true, "本机实时库队列扫描周期（毫秒），缺省 50。");
    cli.addOption("reconcile-ms", true, "全量断面周期对账间隔（毫秒），缺省 5000。");
    cli.addOption("run-for-ms", true, "运行指定毫秒后退出，0 为常驻，缺省 0。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    arp::fep::LinkConfig cfg;
    cfg.instanceName = QString::fromStdString(cli.value("instance"));
    if (cfg.instanceName.isEmpty()) {
        printError(QStringLiteral("--instance 必填"));
        return arp::core::kExitUsage;
    }
    cfg.bundleDir = QString::fromStdString(cli.value("bundle-dir"));
    cfg.initialBundlePath = QString::fromStdString(cli.value("fep-bundle"));
    if (cfg.bundleDir.isEmpty() && cfg.initialBundlePath.isEmpty()) {
        printError(QStringLiteral("--bundle-dir 与 --fep-bundle 至少提供一个"));
        return arp::core::kExitUsage;
    }

    const QString hubAText = QString::fromStdString(cli.value("hub-a"));
    const QString hubBText = QString::fromStdString(cli.value("hub-b"));
    const QStringList listA =
        hubAText.isEmpty() ? QStringList() : hubAText.split(QLatin1Char(','), Qt::KeepEmptyParts);
    const QStringList listB =
        hubBText.isEmpty() ? QStringList() : hubBText.split(QLatin1Char(','), Qt::KeepEmptyParts);
    const int hubCount = listA.size() > listB.size() ? listA.size() : listB.size();
    for (int i = 0; i < hubCount; ++i) {
        arp::fep::HubEndpoint ep;
        if (i < listA.size() &&
            !parseHostPort(listA.at(i), arp::fep::kDefaultHubPortA, &ep.hostA, &ep.portA)) {
            printError(QStringLiteral("--hub-a 参数格式无效：%1").arg(listA.at(i)));
            return arp::core::kExitUsage;
        }
        if (i < listB.size() &&
            !parseHostPort(listB.at(i), arp::fep::kDefaultHubPortB, &ep.hostB, &ep.portB)) {
            printError(QStringLiteral("--hub-b 参数格式无效：%1").arg(listB.at(i)));
            return arp::core::kExitUsage;
        }
        if (!ep.hostA.isEmpty() || !ep.hostB.isEmpty()) {
            cfg.hubs.append(ep);
        }
    }

    if (cli.has("status-name")) {
        cfg.statusSocketName = QString::fromStdString(cli.value("status-name"));
    }

    if (cli.has("scan-ms")) {
        bool ok = false;
        const int v = QString::fromStdString(cli.value("scan-ms")).toInt(&ok);
        if (!ok || v <= 0) {
            printError(QStringLiteral("--scan-ms 需要正整数"));
            return arp::core::kExitUsage;
        }
        cfg.scanIntervalMs = v;
    }
    if (cli.has("reconcile-ms")) {
        bool ok = false;
        const int v = QString::fromStdString(cli.value("reconcile-ms")).toInt(&ok);
        if (!ok || v <= 0) {
            printError(QStringLiteral("--reconcile-ms 需要正整数"));
            return arp::core::kExitUsage;
        }
        cfg.reconcileIntervalMs = v;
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

    arp::fep::LinkService link;
    QString err;
    if (!link.start(cfg, &err)) {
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
    link.stop();
    return rc;
}
