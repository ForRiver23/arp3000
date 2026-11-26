// arp_standby：主备节点产品程序。附着 arp_rtdbmng 建好的实时库段，与对端节点经 A、B 两网判定主备、
// 同步断面、事件、确认与人工状态、改库日志，判定结果写回 RTNODEINFO 和实时库段头（scada 读）。
// 节点的地址、主备偏好和断面同步的点号都从配置库读（node_config.h），现场的地址不进仓库。
// 由 arp_launcher 拉起；启动完成打印 ARP_READY。

#include "node_config.h"
#include "standby_pair_node.h"

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QString>

#include <iostream>
#include <string>

namespace {

const char kProgram[] = "arp_standby";
// A、B 两网的缺省端口：两台节点用同一个端口号（TCP 与 UDP 共用），现场可用 --port-a、--port-b 改。
const int kDefaultPortA = 31810;
const int kDefaultPortB = 31811;
const int kDefaultStartWaitMs = 5000;
const int kMaxStartWaitMs = 600000;

QString valueOf(const arp::core::Cli &cli, const char *name)
{
    return QString::fromStdString(cli.value(name)).trimmed();
}

bool portOf(const arp::core::Cli &cli, const char *name, int fallback, int *port)
{
    if (!cli.has(name)) {
        *port = fallback;
        return true;
    }
    bool ok = false;
    *port = valueOf(cli, name).toInt(&ok);
    return ok && *port > 0 && *port < 65536;
}

void printError(const QString &text)
{
    std::cerr << kProgram << ": " << text.toUtf8().constData() << std::endl;
}

} // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    arp::core::Cli cli(kProgram,
                       "用法：arp_standby --instance <实时库实例> --name <本机节点名> "
                       "--db-config <ini> [选项]");
    cli.addOption("instance", true, "实时库实例名（与 arp_rtdbmng 相同）");
    cli.addOption("name", true, "本机节点名（RTNODEINFO.NODENAME）");
    cli.addOption("peer-name", true, "对端节点名；不给时取节点表里与本机同类型的另一个节点");
    cli.addOption("db-config", true, "配置库连接配置；口令只从环境变量 ARP_DB_PASSWORD 读");
    cli.addOption("port-a", true, "A 网端口，两台节点相同，缺省 31810");
    cli.addOption("port-b", true, "B 网端口，两台节点相同，缺省 31811");
    cli.addOption("status-file", true, "状态文件（JSON），给维护人员和自检看；不给不写");
    cli.addOption("bus-name", true, "总线上的进程名，两台节点相同，缺省 standby_node");
    cli.addOption("start-wait-ms", true, "启动等待对端心跳的最长时间（毫秒），缺省 5000");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (!cli.positional().empty()) {
        printError(QStringLiteral("多余的参数：%1（用 --help 查看用法）")
                       .arg(QString::fromStdString(cli.positional().front())));
        return arp::core::kExitUsage;
    }
    const char *required[] = {"instance", "name", "db-config"};
    for (int i = 0; i < 3; ++i) {
        if (valueOf(cli, required[i]).isEmpty()) {
            printError(
                QStringLiteral("需要 --%1（用 --help 查看用法）").arg(QLatin1String(required[i])));
            return arp::core::kExitUsage;
        }
    }
    int portA = 0;
    int portB = 0;
    if (!portOf(cli, "port-a", kDefaultPortA, &portA)
        || !portOf(cli, "port-b", kDefaultPortB, &portB)) {
        printError(QStringLiteral("端口要是 1 到 65535 的整数"));
        return arp::core::kExitUsage;
    }
    int startWaitMs = kDefaultStartWaitMs;
    if (cli.has("start-wait-ms")) {
        bool ok = false;
        startWaitMs = valueOf(cli, "start-wait-ms").toInt(&ok);
        if (!ok || startWaitMs <= 0 || startWaitMs > kMaxStartWaitMs) {
            printError(QStringLiteral("--start-wait-ms 要是 1 到 %1 的整数").arg(kMaxStartWaitMs));
            return arp::core::kExitUsage;
        }
    }

    arp::standby::PairNodeOptions options;
    options.startWaitMs = startWaitMs;
    options.instance = valueOf(cli, "instance");
    options.dbConfig = valueOf(cli, "db-config");
    options.statusFile = valueOf(cli, "status-file");
    if (cli.has("bus-name")) {
        options.busName = valueOf(cli, "bus-name");
    }
    options.attachRealtime = true;
    options.localPortA = portA;
    options.peerPortA = portA;
    options.localPortB = portB;
    options.peerPortB = portB;
    {
        // 节点参数只在启动时读一次；节点自己另开连接写回 RTNODEINFO、装改库日志和事件。
        arp::db::Database db;
        QString error;
        if (!db.loadFromIni(options.dbConfig, &error) || !db.open(&error)
            || !arp::standby::loadNodeConfig(db, valueOf(cli, "name"), valueOf(cli, "peer-name"),
                                             &options, &error)) {
            printError(QStringLiteral("读不到节点配置：%1").arg(error));
            return arp::core::kExitFailure;
        }
    }
    arp::standby::StandbyPairNode node(options);
    arp::standby::StandbyPairNode::stopOnSignals();
    return node.run();
}
