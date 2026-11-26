// arp_standby：主备节点产品程序。附着 arp_rtdbmng 建好的实时库段，与对端节点经 A、B 两网判定主备、
// 同步断面、事件、确认与人工状态、改库日志，判定结果写回 RTNODEINFO 和实时库段头（scada/front 读）。
// 节点的地址、主备偏好和断面同步的点号从配置库读（node_config.h），支持本地配置缓存回退。
// 由 arp_launcher 拉起；启动完成打印 ARP_READY。

#include "node_config.h"
#include "standby_pair_node.h"

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/text.h"
#include "arp/db/database.h"

#include <QCoreApplication>
#include <QString>
#include <QStringList>

#include <iostream>
#include <string>

namespace {

const char kProgram[] = "arp_standby";
// A、B 两网的缺省端口：两台节点用同一个端口号（TCP 与 UDP 共用），现场可用 --port-a、--port-b 改。
const int kDefaultPortA = 31810;
const int kDefaultPortB = 31811;
const int kDefaultStartWaitMs = 5000;
const int kMaxStartWaitMs = 600000;
const int kDefaultConfirmMs = 1500;
const int kMaxConfirmMs = 60000;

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
    cli.addOption("config-cache", true, "节点配置本地缓存路径（JSON，不含口令）；库不可达时回退装载");
    cli.addOption("port-a", true, "A 网端口，两台节点相同，缺省 31810");
    cli.addOption("port-b", true, "B 网端口，两台节点相同，缺省 31811");
    cli.addOption("status-file", true, "状态文件（JSON），给维护人员和自检看；不给不写");
    cli.addOption("bus-name", true, "总线上的进程名，两台节点相同，缺省 standby_node");
    cli.addOption("start-wait-ms", true, "启动等待对端心跳的最长时间（毫秒），缺省 5000");
    cli.addOption("confirm-ms", true, "备机升主防抖确认时长（毫秒），缺省 1500");
    cli.addOption("witness", true, "外部见证点地址（host:port，逗号分隔多个），隔离时禁止升主");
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
    int confirmMs = kDefaultConfirmMs;
    if (cli.has("confirm-ms")) {
        bool ok = false;
        confirmMs = valueOf(cli, "confirm-ms").toInt(&ok);
        if (!ok || confirmMs < 0 || confirmMs > kMaxConfirmMs) {
            printError(QStringLiteral("--confirm-ms 要是 0 到 %1 的整数").arg(kMaxConfirmMs));
            return arp::core::kExitUsage;
        }
    }

    arp::standby::PairNodeOptions options;
    options.startWaitMs = startWaitMs;
    options.roleChangeConfirmMs = confirmMs;
    options.instance = valueOf(cli, "instance");
    options.dbConfig = valueOf(cli, "db-config");
    options.configCachePath = valueOf(cli, "config-cache");
    options.statusFile = valueOf(cli, "status-file");
    if (cli.has("bus-name")) {
        options.busName = valueOf(cli, "bus-name");
    }
    if (cli.has("witness")) {
        const QStringList items = valueOf(cli, "witness").split(QLatin1Char(','));
        for (int i = 0; i < items.size(); ++i) {
            const QString item = items.at(i).trimmed();
            if (!item.isEmpty()) {
                options.witnessEndpoints.append(item);
            }
        }
    }
    options.attachRealtime = true;
    options.localPortA = portA;
    options.peerPortA = portA;
    options.localPortB = portB;
    options.peerPortB = portB;
    const QString nodeName = valueOf(cli, "name");
    const QString peerName = valueOf(cli, "peer-name");
    {
        // 节点参数优先从配置库装载；成功时刷新本地缓存，库不可达时尝试从缓存回退启动。
        arp::db::Database db;
        QString error;
        const bool loaded = db.loadFromIni(options.dbConfig, &error) && db.open(&error)
                            && arp::standby::loadNodeConfig(db, nodeName, peerName, &options, &error);
        if (loaded) {
            if (!options.configCachePath.isEmpty()) {
                QString cacheError;
                if (!arp::standby::saveNodeConfigCache(options.configCachePath, options,
                                                       &cacheError)) {
                    printError(QStringLiteral("写节点配置缓存失败：%1").arg(cacheError));
                }
            }
        } else {
            QString cacheError;
            bool cacheOk = false;
            if (!options.configCachePath.isEmpty()) {
                arp::standby::PairNodeOptions cached = options;
                if (arp::standby::loadNodeConfigCache(options.configCachePath, &cached,
                                                      &cacheError)
                    && cached.nodeName == nodeName) {
                    options = cached;
                    cacheOk = true;
                    printError(QStringLiteral("配置库暂不可达（%1），已从本地缓存回退启动").arg(error));
                }
            }
            if (!cacheOk) {
                if (!cacheError.isEmpty()) {
                    printError(QStringLiteral("读不到节点配置：%1；缓存回退亦失败：%2")
                                   .arg(error, cacheError));
                } else {
                    printError(QStringLiteral("读不到节点配置：%1").arg(error));
                }
                return arp::core::kExitFailure;
            }
        }
    }
    arp::standby::StandbyPairNode node(options);
    arp::standby::StandbyPairNode::stopOnSignals();
    return node.run();
}
