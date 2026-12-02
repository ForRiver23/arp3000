// arp_fep_deploy：分离前置配置包离线打包、校验与显式人工下发/回滚工具。
// 所有下发均为运维显式触发，绝不在配置库改动时自动推送。
//
// 常用子动作（互斥）：
//   --list-nodes --db <database.ini>
//   --export --db <database.ini> --node-alia <id> --out <file.arpfep> [--publisher <人>] [--note <说明>]
//   --inspect --bundle <file.arpfep>
//   --status (--instance <实例名> | --hub-ctl <管理通道名>)
//   --push (--db <database.ini> | --bundle <file.arpfep>) --node-alia <id> (--instance <实例名> | --hub-ctl <通道>)
//   --rollback --node-alia <id> (--instance <实例名> | --hub-ctl <通道>)

#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/fep/hub_control.h"
#include "arp/front/fep_bundle.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTextStream>

#include <cstdio>
#include <string>
#include <vector>

namespace {

const char kProgramName[] = "arp_fep_deploy";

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

QString resolveHubControl(const arp::core::Cli& cli)
{
    if (cli.has("hub-ctl")) {
        return QString::fromStdString(cli.value("hub-ctl"));
    }
    if (cli.has("instance")) {
        return arp::fep::hubControlName(QString::fromStdString(cli.value("instance")));
    }
    return QString();
}

QJsonObject bundleSummaryJson(const arp::front::FepBundle& b)
{
    QJsonObject o;
    o.insert(QStringLiteral("formatVersion"), b.meta.formatVersion);
    o.insert(QStringLiteral("bundleId"), b.meta.bundleId);
    o.insert(QStringLiteral("nodeAliaId"), static_cast<double>(b.meta.nodeAliaId));
    o.insert(QStringLiteral("nodeName"), b.meta.nodeName);
    o.insert(QStringLiteral("dbConfigVersion"), static_cast<double>(b.meta.dbConfigVersion));
    o.insert(QStringLiteral("publishedAtUtc"), b.meta.publishedAtUtc);
    o.insert(QStringLiteral("publisher"), b.meta.publisher);
    o.insert(QStringLiteral("note"), b.meta.note);
    o.insert(QStringLiteral("sha256"), b.meta.sha256);
    o.insert(QStringLiteral("siteKeyProtected"), b.meta.siteKeyProtected);
    o.insert(QStringLiteral("portCount"), b.ports.size());
    o.insert(QStringLiteral("forwardCount"), b.forwards.size());
    o.insert(QStringLiteral("catalogAnalogs"), b.catalog.analogs.size());
    o.insert(QStringLiteral("catalogDigitals"), b.catalog.digitals.size());
    o.insert(QStringLiteral("catalogPowers"), b.catalog.powers.size());
    o.insert(QStringLiteral("catalogControls"), b.catalog.controls.size());
    o.insert(QStringLiteral("ownedAnalogs"), static_cast<int>(b.ownedAnalogIds().size()));
    o.insert(QStringLiteral("ownedDigitals"), static_cast<int>(b.ownedDigitalIds().size()));
    o.insert(QStringLiteral("ownedPowers"), static_cast<int>(b.ownedPowerIds().size()));
    o.insert(QStringLiteral("ownedControlTargets"),
             static_cast<int>(b.ownedControlTargets().size()));
    return o;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);

    arp::core::Cli cli(kProgramName, "用法：arp_fep_deploy <动作> [选项]");
    cli.addOption("list-nodes", false, "列出配置库 RTNODEINFO 中的节点。");
    cli.addOption("export", false, "从配置库按 --node-alia 导出加密二进制配置包（.arpfep）。");
    cli.addOption("inspect", false, "验签解密并查看 .arpfep 二进制配置包摘要与保护模式。");
    cli.addOption("status", false, "查询中心汇聚服务（arp_mod_fep_hub）当前在线前置节点状态。");
    cli.addOption("push", false, "显式人工下发配置包到指定在线前置节点并触发热重载。");
    cli.addOption("rollback", false, "向指定在线前置节点下发回滚指令（切回 previous.arpfep）。");
    cli.addOption("db", true, "中心配置库 database.ini 路径。");
    cli.addOption("bundle", true, "离线 .arpfep 配置包文件路径。");
    cli.addOption("out", true, "--export 输出文件路径（.arpfep）。");
    cli.addOption("node-alia", true, "目标前置通讯逻辑节点号（NODEALIAID）。");
    cli.addOption("instance", true, "中心实时库实例名（推导管理通道名）。");
    cli.addOption("hub-ctl", true, "中心汇聚服务管理通道名（覆盖 --instance 推导值）。");
    cli.addOption("publisher", true, "发布人名称（记录在配置包元信息中）。");
    cli.addOption("note", true, "发布备注说明。");
    cli.addOption("timeout-ms", true, "管理通道等待超时（毫秒），缺省 15000。");
    cli.addOption("json", false, "以 JSON 格式输出结果（供组态工具或脚本解析）。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const int actions = (cli.has("list-nodes") ? 1 : 0) + (cli.has("export") ? 1 : 0) +
                        (cli.has("inspect") ? 1 : 0) + (cli.has("status") ? 1 : 0) +
                        (cli.has("push") ? 1 : 0) + (cli.has("rollback") ? 1 : 0);
    if (actions != 1) {
        printError(
            QStringLiteral("请指定且仅指定一个动作：--list-nodes / --export / --inspect / --status / "
                           "--push / --rollback"));
        return arp::core::kExitUsage;
    }

    const bool asJson = cli.has("json");
    int timeoutMs = 15000;
    if (cli.has("timeout-ms")) {
        bool ok = false;
        timeoutMs = QString::fromStdString(cli.value("timeout-ms")).toInt(&ok);
        if (!ok || timeoutMs <= 0) {
            printError(QStringLiteral("--timeout-ms 需要正整数"));
            return arp::core::kExitUsage;
        }
    }

    if (cli.has("list-nodes")) {
        const QString dbIni = QString::fromStdString(cli.value("db"));
        if (dbIni.isEmpty()) {
            printError(QStringLiteral("--list-nodes 需要 --db"));
            return arp::core::kExitUsage;
        }
        QVector<arp::front::FepNodeEndpoint> nodes;
        QString err;
        if (!arp::front::FepBundle::listNodesFromDatabase(dbIni, &nodes, &err)) {
            printError(err);
            return arp::core::kExitFailure;
        }
        if (asJson) {
            QJsonArray arr;
            for (int i = 0; i < nodes.size(); ++i) {
                const arp::front::FepNodeEndpoint& n = nodes.at(i);
                QJsonObject o;
                o.insert(QStringLiteral("nodeId"), static_cast<double>(n.nodeId));
                o.insert(QStringLiteral("nodeAliaId"), static_cast<double>(n.nodeAliaId));
                o.insert(QStringLiteral("nodeName"), n.nodeName);
                o.insert(QStringLiteral("nodeAliaName"), n.nodeAliaName);
                o.insert(QStringLiteral("nodeType"), static_cast<double>(n.nodeType));
                o.insert(QStringLiteral("addressA"), n.addressA);
                o.insert(QStringLiteral("addressB"), n.addressB);
                arr.append(o);
            }
            QJsonObject root;
            root.insert(QStringLiteral("ok"), true);
            root.insert(QStringLiteral("nodes"), arr);
            printUtf8(stdout, QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            for (int i = 0; i < nodes.size(); ++i) {
                const arp::front::FepNodeEndpoint& n = nodes.at(i);
                printUtf8(stdout, QStringLiteral("NODEALIAID=%1 名称=%2 别名=%3 A网=%4 B网=%5\n")
                                      .arg(n.nodeAliaId)
                                      .arg(n.nodeName, n.nodeAliaName, n.addressA, n.addressB));
            }
        }
        return arp::core::kExitOk;
    }

    if (cli.has("export")) {
        const QString dbIni = QString::fromStdString(cli.value("db"));
        const QString outPath = QString::fromStdString(cli.value("out"));
        if (dbIni.isEmpty() || outPath.isEmpty()) {
            printError(QStringLiteral("--export 需要 --db 与 --out"));
            return arp::core::kExitUsage;
        }
        qint64 nodeAliaId = 0;
        if (cli.has("node-alia")) {
            bool ok = false;
            nodeAliaId = QString::fromStdString(cli.value("node-alia")).toLongLong(&ok);
            if (!ok || nodeAliaId < 0) {
                printError(QStringLiteral("--node-alia 需要不小于 0 的整数"));
                return arp::core::kExitUsage;
            }
        }
        arp::front::FepBundle bundle;
        QString err;
        if (!arp::front::FepBundle::exportFromDatabase(
                dbIni, nodeAliaId, QString::fromStdString(cli.value("publisher")),
                QString::fromStdString(cli.value("note")), &bundle, &err)) {
            printError(err);
            return arp::core::kExitFailure;
        }
        if (!bundle.saveToFile(outPath, &err)) {
            printError(err);
            return arp::core::kExitFailure;
        }
        if (asJson) {
            QJsonObject root = bundleSummaryJson(bundle);
            root.insert(QStringLiteral("ok"), true);
            root.insert(QStringLiteral("outPath"), outPath);
            printUtf8(stdout, QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            printUtf8(stdout,
                      QStringLiteral("已导出配置包：%1\n节点=%2(%3) 版本=%4 采集口=%5 转发=%6 SHA256=%7\n")
                          .arg(outPath)
                          .arg(bundle.meta.nodeAliaId)
                          .arg(bundle.meta.nodeName)
                          .arg(bundle.meta.dbConfigVersion)
                          .arg(bundle.ports.size())
                          .arg(bundle.forwards.size())
                          .arg(bundle.meta.sha256));
        }
        return arp::core::kExitOk;
    }

    if (cli.has("inspect")) {
        const QString bundlePath = QString::fromStdString(cli.value("bundle"));
        if (bundlePath.isEmpty()) {
            printError(QStringLiteral("--inspect 需要 --bundle"));
            return arp::core::kExitUsage;
        }
        arp::front::FepBundle bundle;
        QString err;
        if (!arp::front::FepBundle::loadFromFile(bundlePath, &bundle, &err)) {
            printError(err);
            return arp::core::kExitFailure;
        }
        if (asJson) {
            QJsonObject root = bundleSummaryJson(bundle);
            root.insert(QStringLiteral("ok"), true);
            printUtf8(stdout, QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
        } else {
            printUtf8(stdout,
                      QStringLiteral("配置包校验通过：%1\n"
                                     "  bundleId=%2  格式=二进制v%3  保护=%4\n"
                                     "  节点=%5 (%6)\n"
                                     "  配置库版本=%7  发布时间=%8  发布人=%9\n"
                                     "  采集口=%10  调度转发=%11  遥测=%12  遥信=%13  遥脉=%14  遥控目标=%15\n"
                                     "  SHA256=%16\n")
                          .arg(bundlePath, bundle.meta.bundleId)
                          .arg(bundle.meta.formatVersion)
                          .arg(bundle.meta.siteKeyProtected
                                   ? QStringLiteral("站内密钥(ChaCha20+HMAC-SHA256)")
                                   : QStringLiteral("内置封装(ChaCha20+HMAC-SHA256)"))
                          .arg(bundle.meta.nodeAliaId)
                          .arg(bundle.meta.nodeName)
                          .arg(bundle.meta.dbConfigVersion)
                          .arg(bundle.meta.publishedAtUtc, bundle.meta.publisher)
                          .arg(bundle.ports.size())
                          .arg(bundle.forwards.size())
                          .arg(bundle.ownedAnalogIds().size())
                          .arg(bundle.ownedDigitalIds().size())
                          .arg(bundle.ownedPowerIds().size())
                          .arg(bundle.ownedControlTargets().size())
                          .arg(bundle.meta.sha256));
        }
        return arp::core::kExitOk;
    }

    const QString ctlName = resolveHubControl(cli);
    if (ctlName.isEmpty()) {
        printError(QStringLiteral("请通过 --instance 或 --hub-ctl 指定中心汇聚服务管理通道"));
        return arp::core::kExitUsage;
    }
    arp::fep::HubControlClient client(ctlName);

    if (cli.has("status")) {
        arp::fep::HubStatusSnapshot snap;
        QString err;
        if (!client.requestStatus(&snap, &err, timeoutMs)) {
            printError(err);
            return arp::core::kExitFailure;
        }
        if (asJson) {
            printUtf8(stdout, QString::fromUtf8(
                                  QJsonDocument(arp::fep::statusToJson(snap))
                                      .toJson(QJsonDocument::Indented)));
        } else {
            printUtf8(stdout, QStringLiteral("中心汇聚服务 角色=%1 任期=%2 A网端口=%3 B网端口=%4 在线前置=%5\n")
                                  .arg(snap.serverRole)
                                  .arg(snap.roleEpoch)
                                  .arg(snap.listenPortA)
                                  .arg(snap.listenPortB)
                                  .arg(snap.peers.size()));
            for (int i = 0; i < snap.peers.size(); ++i) {
                const arp::fep::FepPeerStatus& p = snap.peers.at(i);
                printUtf8(stdout,
                          QStringLiteral("  节点 %1(%2) A网=%3(%4) B网=%5(%6) 配置版本=%7 SHA256=%8 端口=%9 转发=%10\n")
                              .arg(p.nodeAliaId)
                              .arg(p.nodeName)
                              .arg(p.planeAUp ? QStringLiteral("在线") : QStringLiteral("断开"),
                                   p.peerAddressA)
                              .arg(p.planeBUp ? QStringLiteral("在线") : QStringLiteral("断开"),
                                   p.peerAddressB)
                              .arg(p.dbConfigVersion)
                              .arg(p.bundleSha256.left(12))
                              .arg(p.portCount)
                              .arg(p.forwardCount));
            }
        }
        return arp::core::kExitOk;
    }

    bool nodeOk = false;
    const qint64 targetNode =
        cli.has("node-alia") ? QString::fromStdString(cli.value("node-alia")).toLongLong(&nodeOk)
                             : 0;
    if (!nodeOk || targetNode <= 0) {
        printError(QStringLiteral("--push / --rollback 需要正整数 --node-alia"));
        return arp::core::kExitUsage;
    }

    if (cli.has("push")) {
        QByteArray rawBundle;
        const QString dbIni = QString::fromStdString(cli.value("db"));
        const QString bundlePath = QString::fromStdString(cli.value("bundle"));
        if (dbIni.isEmpty() == bundlePath.isEmpty()) {
            printError(QStringLiteral("--push 需要 --db 或 --bundle 二选一"));
            return arp::core::kExitUsage;
        }
        QString err;
        if (!dbIni.isEmpty()) {
            arp::front::FepBundle bundle;
            if (!arp::front::FepBundle::exportFromDatabase(
                    dbIni, targetNode, QString::fromStdString(cli.value("publisher")),
                    QString::fromStdString(cli.value("note")), &bundle, &err)) {
                printError(err);
                return arp::core::kExitFailure;
            }
            if (!bundle.encodeWithSecret(arp::front::FepBundle::envSecret(),
                                         arp::front::FepBundle::envRequireSiteKey(), &rawBundle,
                                         nullptr, &err)) {
                printError(err);
                return arp::core::kExitFailure;
            }
        } else {
            QFile f(bundlePath);
            if (!f.open(QIODevice::ReadOnly)) {
                printError(QStringLiteral("读取配置包失败 %1：%2").arg(bundlePath, f.errorString()));
                return arp::core::kExitFailure;
            }
            rawBundle = f.readAll();
            f.close();
            arp::front::FepBundle check;
            if (!arp::front::FepBundle::decode(rawBundle, &check, &err)) {
                printError(err);
                return arp::core::kExitFailure;
            }
        }

        arp::fep::HubDeployResult res;
        if (!client.pushBundle(targetNode, rawBundle, &res, &err, timeoutMs)) {
            if (asJson) {
                res.ok = false;
                res.nodeAliaId = targetNode;
                res.error = err;
                printUtf8(stdout, QString::fromUtf8(
                                      QJsonDocument(arp::fep::deployResultToJson(res))
                                          .toJson(QJsonDocument::Indented)));
            } else {
                printError(err);
            }
            return arp::core::kExitFailure;
        }
        if (asJson) {
            printUtf8(stdout, QString::fromUtf8(
                                  QJsonDocument(arp::fep::deployResultToJson(res))
                                      .toJson(QJsonDocument::Indented)));
        } else {
            printUtf8(stdout, QStringLiteral("下发成功：节点=%1 配置版本=%2 SHA256=%3 时间=%4\n")
                                  .arg(res.nodeAliaId)
                                  .arg(res.dbConfigVersion)
                                  .arg(res.bundleSha256)
                                  .arg(res.publishedAtUtc));
        }
        return arp::core::kExitOk;
    }

    // --rollback
    arp::fep::HubDeployResult res;
    QString err;
    if (!client.rollbackBundle(targetNode, &res, &err, timeoutMs)) {
        if (asJson) {
            res.ok = false;
            res.nodeAliaId = targetNode;
            res.error = err;
            printUtf8(stdout, QString::fromUtf8(
                                  QJsonDocument(arp::fep::deployResultToJson(res))
                                      .toJson(QJsonDocument::Indented)));
        } else {
            printError(err);
        }
        return arp::core::kExitFailure;
    }
    if (asJson) {
        printUtf8(stdout, QString::fromUtf8(
                              QJsonDocument(arp::fep::deployResultToJson(res))
                                  .toJson(QJsonDocument::Indented)));
    } else {
        printUtf8(stdout, QStringLiteral("回滚成功：节点=%1 恢复配置版本=%2 SHA256=%3\n")
                              .arg(res.nodeAliaId)
                              .arg(res.dbConfigVersion)
                              .arg(res.bundleSha256));
    }
    return arp::core::kExitOk;
}
