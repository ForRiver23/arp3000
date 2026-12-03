// arp_mod_seqctrl：独立顺控与 IEC 61850 保护定值区切换服务插件（对应 NS3000-S seqctrlserver）。
// 命令行参数：
//   --instance <实例名>          实时库实例名（运行模式必填）
//   --db-config <database.ini>   数据库连接配置文件（运行/校验/列票模式必填）
//   --ctl-name <套接字名>        本机 JSON 控制套接字名（缺省 arp3000.<instance>.seqctrl）
//   --redundant                  双机冗余模式（非有效主机租约一律按备机处理，降备立即中止在途顺控）
//   --tick-ms <毫秒>             状态机巡检节拍（缺省 100ms，范围 20~5000ms）
//   --run-for-ms <毫秒>          运行指定毫秒后自动退出（0 为常驻，缺省 0）
//   --validate                   连库校验全部顺控票、脚本公式与定值区配置并退出
//   --list-tickets               连库列出已配置的设备态组、顺控票与 61850 SGCB 并退出
//   --send-cmd <JSON>            向运行中的顺控服务本机套接字发送单条 JSON 命令并打印应答

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/seqctrl/seq_runtime.h"
#include "arp/seqctrl/seq_store.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonParseError>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

const char kProgramName[] = "arp_seqctrl";
volatile std::sig_atomic_t g_stopRequested = 0;

void onStopSignal() { g_stopRequested = 1; }

void printUtf8(FILE *stream, const QString &text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

void printError(const QString &text) {
    printUtf8(stderr, QString::fromLatin1(kProgramName) + QStringLiteral(": ") + text +
                          QStringLiteral("\n"));
}

int runValidateMode(const QString &dbConfig) {
    if (dbConfig.isEmpty()) {
        printError(QStringLiteral("--validate 需要指定 --db-config"));
        return arp::core::kExitUsage;
    }
    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }
    arp::seqctrl::SeqCatalog cat;
    if (!arp::seqctrl::SeqStore::loadCatalog(&db, &cat, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }
    QVector<arp::seqctrl::SeqValidationIssue> issues;
    const bool ok = arp::seqctrl::SeqStore::validateCatalog(cat, &issues);
    for (int i = 0; i < issues.size(); ++i) {
        const arp::seqctrl::SeqValidationIssue &iss = issues.at(i);
        printUtf8(iss.isError ? stderr : stdout,
                  QStringLiteral("%1: [%2] %3: %4\n")
                      .arg(QString::fromLatin1(kProgramName),
                           iss.isError ? QStringLiteral("ERROR") : QStringLiteral("WARN"),
                           iss.target, iss.message));
    }
    if (!ok) {
        return arp::core::kExitFailure;
    }
    printUtf8(stdout, QStringLiteral("OK groups=%1 statuses=%2 tickets=%3 sgcbs=%4\n")
                          .arg(cat.groups.size())
                          .arg(cat.statuses.size())
                          .arg(cat.tickets.size())
                          .arg(cat.sgcbsByUnit.size()));
    return arp::core::kExitOk;
}

int runListMode(const QString &dbConfig) {
    if (dbConfig.isEmpty()) {
        printError(QStringLiteral("--list-tickets 需要指定 --db-config"));
        return arp::core::kExitUsage;
    }
    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }
    arp::seqctrl::SeqCatalog cat;
    if (!arp::seqctrl::SeqStore::loadCatalog(&db, &cat, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    QList<qint64> gIds = cat.groups.keys();
    std::sort(gIds.begin(), gIds.end());
    for (int i = 0; i < gIds.size(); ++i) {
        const arp::seqctrl::DevStatusGroup &g = cat.groups.value(gIds.at(i));
        printUtf8(stdout, QStringLiteral("GROUP id=%1 name=%2 bay=%3 linkVirtualYs=%4\n")
                              .arg(g.DEVSTATUSGROUPID)
                              .arg(g.DEVSTATUSGROUPNAME)
                              .arg(g.BAYID)
                              .arg(g.LINKVIRTUALSEQYSID));
    }

    QList<qint64> tIds = cat.tickets.keys();
    std::sort(tIds.begin(), tIds.end());
    for (int i = 0; i < tIds.size(); ++i) {
        const arp::seqctrl::SeqTicket &t = cat.tickets.value(tIds.at(i));
        printUtf8(stdout,
                  QStringLiteral("TICKET id=%1 name=%2 group=%3 src=%4 dst=%5 items=%6 linkYk=%7\n")
                      .arg(t.SEQCTRLTICKETID)
                      .arg(t.SEQCTRLTICKETNAME)
                      .arg(t.DEVSTATUSGROUPID)
                      .arg(t.SOURCEDEVSTATEID)
                      .arg(t.TARGETDEVSTATEID)
                      .arg(t.items.size())
                      .arg(t.LINKSEQYKID));
    }

    QList<qint64> uIds = cat.sgcbsByUnit.keys();
    std::sort(uIds.begin(), uIds.end());
    for (int i = 0; i < uIds.size(); ++i) {
        const arp::seqctrl::SgcbMeta &sg = cat.sgcbsByUnit.value(uIds.at(i));
        printUtf8(stdout, QStringLiteral("SGCB unit=%1 name=%2 ref=%3/%4\n")
                              .arg(sg.deviceId)
                              .arg(sg.unitName)
                              .arg(sg.ldName)
                              .arg(sg.sgcbName));
    }
    return arp::core::kExitOk;
}

int runSendCmdMode(const QString &sockName, const QString &jsonText) {
    if (sockName.isEmpty()) {
        printError(QStringLiteral("--send-cmd 需要指定 --ctl-name 或 --instance"));
        return arp::core::kExitUsage;
    }
    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonText.toUtf8(), &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        printError(
            QStringLiteral("--send-cmd 参数不是合法的 JSON 对象：%1").arg(parseErr.errorString()));
        return arp::core::kExitUsage;
    }
    QJsonObject resp;
    QString err;
    if (!arp::seqctrl::SeqRuntime::sendLocalCommand(sockName, doc.object(), &resp, &err, 5000)) {
        printError(err);
        return arp::core::kExitFailure;
    }
    const QByteArray out = QJsonDocument(resp).toJson(QJsonDocument::Compact);
    printUtf8(stdout, QString::fromUtf8(out) + QStringLiteral("\n"));
    return resp.value(QStringLiteral("ok")).toBool(false) ? arp::core::kExitOk
                                                          : arp::core::kExitFailure;
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    g_stopRequested = 0;

    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    arp::core::Cli cli(kProgramName, "用法：arp_service --module arp_mod_seqctrl -- [选项]");
    cli.addOption("instance", true, "实时库实例名（运行模式必填）。");
    cli.addOption("db-config", true, "数据库连接配置文件（database.ini）。");
    cli.addOption("ctl-name", true, "本机控制套接字名（缺省 arp3000.<instance>.seqctrl）。");
    cli.addOption("redundant", false, "双机冗余模式（备机与租约失效一律不发令，降备中止在途票）。");
    cli.addOption("tick-ms", true, "状态机巡检节拍毫秒数，缺省 100。");
    cli.addOption("run-for-ms", true, "运行指定毫秒后退出，0 为常驻，缺省 0。");
    cli.addOption("validate", false, "连库静态校验全部顺控票、脚本与定值区配置并退出。");
    cli.addOption("list-tickets", false, "连库列出已配置的设备态组、顺控票与 61850 SGCB 并退出。");
    cli.addOption("send-cmd", true, "向运行中的顺控服务发送 JSON 命令并打印应答。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const QString dbConfig = QString::fromStdString(cli.value("db-config"));
    const QString instanceName = QString::fromStdString(cli.value("instance"));
    const QString ctlName = cli.has("ctl-name")
                                ? QString::fromStdString(cli.value("ctl-name"))
                                : arp::seqctrl::SeqRuntime::defaultSocketName(instanceName);

    if (cli.has("validate")) {
        return runValidateMode(dbConfig);
    }
    if (cli.has("list-tickets")) {
        return runListMode(dbConfig);
    }
    if (cli.has("send-cmd")) {
        return runSendCmdMode(ctlName, QString::fromStdString(cli.value("send-cmd")));
    }

    arp::seqctrl::SeqRuntimeConfig cfg;
    cfg.instanceName = instanceName;
    cfg.dbConfigPath = dbConfig;
    cfg.controlSocketName = ctlName;
    cfg.redundant = cli.has("redundant");

    if (cfg.instanceName.isEmpty() || cfg.dbConfigPath.isEmpty()) {
        printError(QStringLiteral("--instance 和 --db-config 必填"));
        return arp::core::kExitUsage;
    }

    int tickMs = 100;
    if (cli.has("tick-ms")) {
        bool ok = false;
        tickMs = QString::fromStdString(cli.value("tick-ms")).toInt(&ok);
        if (!ok || tickMs < 20 || tickMs > 5000) {
            printError(QStringLiteral("--tick-ms 需要 20~5000 的整数"));
            return arp::core::kExitUsage;
        }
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

    arp::core::installStopHandler(&onStopSignal);

    arp::seqctrl::SeqRuntime runtime;
    QString err;
    if (!runtime.start(cfg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("arp_seqctrl instance=%1 groups=%2 tickets=%3 ctl=%4\nARP_READY\n")
                  .arg(cfg.instanceName)
                  .arg(runtime.groupCount())
                  .arg(runtime.ticketCount())
                  .arg(runtime.controlSocketName()));

    QTimer tickTimer;
    tickTimer.setInterval(tickMs);
    QObject::connect(&tickTimer, &QTimer::timeout, [&]() {
        if (g_stopRequested != 0) {
            app.quit();
            return;
        }
        const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 nowMonoMs = arp::rtdb::RtdbMng::monotonicNowMs();
        runtime.tick(nowUtcMs, nowMonoMs);
    });
    tickTimer.start();

    if (runForMs > 0) {
        QTimer::singleShot(static_cast<int>(runForMs), &app, SLOT(quit()));
    }

    const int rc = app.exec();
    tickTimer.stop();
    runtime.stop();
    return rc;
}
