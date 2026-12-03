// arp_mod_agvc：场站 AGVC（AGC / AVC / 一次调频）自动闭环控制独立服务插件。
// 命令行参数：
//   --instance <实例名>          实时库实例名（运行模式必填）
//   --db-config <database.ini>   数据库连接配置文件（运行/导入/导出模式必填）
//   --redundant                  双机冗余模式（非有效主机租约一律按备机跟踪，绝不发令）
//   --tick-ms <毫秒>             控制节拍（缺省 200ms；存在软件 PFR 快环对象时自动降至 <=50ms）
//   --run-for-ms <毫秒>          运行指定毫秒后自动收尾退出（0 为常驻，缺省 0）
//   --validate-package <文件>    离线校验加密 .arpctl 策略包（提供 --db-config 时连库校验点表）
//   --import-package <文件>      校验并单事务发布 .arpctl 策略包至配置库
//   --export-package <文件>      从配置库导出指定调节对象的加密 .arpctl 策略包
//   --show-config                打印配置库中的 AGVC 关系配置（可配合 --object-id 过滤）
//   --set-param <键=值>          在线修改单个 AGVC 配置参数并记在线改库日志（无需重启）
//   --object-id <对象号>         --export-package / --show-config / --set-param 指定的 AGVCADJUSTOBJID
//   --operator <操作人>          --import-package / --set-param 写入在线改库日志的操作人名

#include "arp/agvc/agvc_package.h"
#include "arp/agvc/agvc_runtime.h"
#include "arp/agvc/agvc_store.h"
#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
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

const char kProgramName[] = "arp_agvc";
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

int runValidateMode(const QString& filePath, const QString& dbConfig)
{
    arp::agvc::ObjectPackage pkg;
    QString err;
    if (!arp::agvc::AgvcPackageCodec::loadPackageFile(filePath, &pkg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    arp::agvc::ValidationCatalog catalog;
    if (!dbConfig.isEmpty()) {
        arp::db::Database db;
        if (!db.loadFromIni(dbConfig, &err) || !db.open(&err) ||
            !arp::agvc::AgvcStore::loadValidationCatalog(&db, &catalog, &err)) {
            printError(err);
            return arp::core::kExitFailure;
        }
    }

    QVector<arp::agvc::ValidationIssue> issues;
    const bool ok = arp::agvc::PackageValidator::validate(pkg, catalog, &issues);
    for (int i = 0; i < issues.size(); ++i) {
        const arp::agvc::ValidationIssue& iss = issues.at(i);
        printUtf8(iss.isError ? stderr : stdout,
                  QStringLiteral("%1: [%2] %3: %4\n")
                      .arg(QString::fromLatin1(kProgramName),
                           iss.isError ? QStringLiteral("ERROR") : QStringLiteral("WARN"),
                           iss.field, iss.message));
    }
    if (!ok) {
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("OK object=%1 name=%2 units=%3 crc32=0x%4 sha256=%5 siteKey=%6\n")
                  .arg(pkg.objectId)
                  .arg(pkg.objectName)
                  .arg(pkg.units.size())
                  .arg(QString::number(pkg.crc32, 16).rightJustified(8, QLatin1Char('0')))
                  .arg(pkg.sha256)
                  .arg(pkg.siteKeyProtected ? 1 : 0));
    return arp::core::kExitOk;
}

int runImportMode(const QString& filePath, const QString& dbConfig, const QString& opName)
{
    if (dbConfig.isEmpty()) {
        printError(QStringLiteral("--import-package 需要指定 --db-config"));
        return arp::core::kExitUsage;
    }

    arp::agvc::ObjectPackage pkg;
    QString err;
    if (!arp::agvc::AgvcPackageCodec::loadPackageFile(filePath, &pkg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    arp::db::Database db;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    arp::agvc::ValidationCatalog catalog;
    if (!arp::agvc::AgvcStore::loadValidationCatalog(&db, &catalog, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    QVector<arp::agvc::ValidationIssue> issues;
    if (!arp::agvc::PackageValidator::validate(pkg, catalog, &issues)) {
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).isError) {
                printError(QStringLiteral("%1: %2").arg(issues.at(i).field, issues.at(i).message));
            }
        }
        return arp::core::kExitFailure;
    }

    qint64 version = 0;
    if (!arp::agvc::AgvcStore::publishPackage(&db, pkg, opName, &version, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("PUBLISHED object=%1 version=%2 crc32=0x%3\n")
                  .arg(pkg.objectId)
                  .arg(version)
                  .arg(QString::number(pkg.crc32, 16).rightJustified(8, QLatin1Char('0'))));
    return arp::core::kExitOk;
}

int runExportMode(const QString& filePath, const QString& dbConfig, qint64 objectId)
{
    if (dbConfig.isEmpty() || objectId <= 0) {
        printError(QStringLiteral("--export-package 需要指定 --db-config 和正整数 --object-id"));
        return arp::core::kExitUsage;
    }

    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    arp::agvc::ObjectPackage pkg;
    if (!arp::agvc::AgvcStore::loadObjectById(&db, objectId, &pkg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }
    if (!arp::agvc::AgvcPackageCodec::savePackageFile(filePath, pkg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("EXPORTED object=%1 file=%2 crc32=0x%3\n")
                  .arg(pkg.objectId)
                  .arg(filePath)
                  .arg(QString::number(pkg.crc32, 16).rightJustified(8, QLatin1Char('0'))));
    return arp::core::kExitOk;
}

int runShowConfigMode(const QString& dbConfig, qint64 filterObjectId)
{
    if (dbConfig.isEmpty()) {
        printError(QStringLiteral("--show-config 需要指定 --db-config"));
        return arp::core::kExitUsage;
    }

    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    QVector<arp::agvc::LoadedObject> loaded;
    if (!arp::agvc::AgvcStore::loadObjects(&db, &loaded, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    int shown = 0;
    for (int i = 0; i < loaded.size(); ++i) {
        const arp::agvc::LoadedObject& lo = loaded.at(i);
        const arp::agvc::ObjectPackage& p = lo.package;
        if (filterObjectId > 0 && p.objectId != filterObjectId) {
            continue;
        }
        ++shown;
        printUtf8(stdout,
                  QStringLiteral("OBJECT id=%1 type=%2 siteId=%3 source=%4 crc32=0x%5 name=%6\n")
                      .arg(p.objectId)
                      .arg(p.objectType)
                      .arg(p.siteId)
                      .arg(lo.loadedFromRelational ? QStringLiteral("relational")
                                                   : QStringLiteral("fileconf"))
                      .arg(QString::number(p.crc32, 16).rightJustified(8, QLatin1Char('0')))
                      .arg(p.objectName));
        printUtf8(stdout,
                  QStringLiteral("  flags: agc.enabled=%1 avc.enabled=%2 debugMode=%3 "
                                 "remoteMode=%4\n")
                      .arg(p.agc.enabled ? 1 : 0)
                      .arg(p.avc.enabled ? 1 : 0)
                      .arg(p.debugMode ? 1 : 0)
                      .arg(p.remoteMode ? 1 : 0));
        printUtf8(stdout,
                  QStringLiteral("  agc: targetSource=%1 allocPolicy=%2 scheduleTargetMw=%3 "
                                 "pMin=%4 pMax=%5 deadbandMw=%6 rampMwPerMin=%7 kp=%8 ki=%9 "
                                 "periodMs=%10\n")
                      .arg(static_cast<int>(p.agc.targetSource))
                      .arg(static_cast<int>(p.agc.allocPolicy))
                      .arg(p.agc.scheduleTargetMw, 0, 'g', 8)
                      .arg(p.agc.pMinStationMw, 0, 'g', 8)
                      .arg(p.agc.pMaxStationMw, 0, 'g', 8)
                      .arg(p.agc.deadbandMw, 0, 'g', 8)
                      .arg(p.agc.rampMwPerMin, 0, 'g', 8)
                      .arg(p.agc.kp, 0, 'g', 8)
                      .arg(p.agc.ki, 0, 'g', 8)
                      .arg(p.agc.periodMs));
        printUtf8(stdout,
                  QStringLiteral("  avc: mode=%1 pqPolicy=%2 targetVoltageKv=%3 vMin=%4 vMax=%5 "
                                 "vDeadbandKv=%6 kp=%7 ki=%8 periodMs=%9\n")
                      .arg(static_cast<int>(p.avc.mode))
                      .arg(static_cast<int>(p.avc.pqPolicy))
                      .arg(p.avc.targetVoltageKv, 0, 'g', 8)
                      .arg(p.avc.vMinKv, 0, 'g', 8)
                      .arg(p.avc.vMaxKv, 0, 'g', 8)
                      .arg(p.avc.vDeadbandKv, 0, 'g', 8)
                      .arg(p.avc.kp, 0, 'g', 8)
                      .arg(p.avc.ki, 0, 'g', 8)
                      .arg(p.avc.periodMs));
        printUtf8(stdout,
                  QStringLiteral("  pfr: mode=%1 nominalFreqHz=%2 deadbandHz=%3 droopRatio=%4 "
                                 "maxDeltaPMw=%5\n  units: count=%6\n")
                      .arg(static_cast<int>(p.pfr.mode))
                      .arg(p.pfr.nominalFreqHz, 0, 'g', 8)
                      .arg(p.pfr.deadbandHz, 0, 'g', 8)
                      .arg(p.pfr.droopRatio, 0, 'g', 8)
                      .arg(p.pfr.maxDeltaPMw, 0, 'g', 8)
                      .arg(p.units.size()));
        for (int u = 0; u < p.units.size(); ++u) {
            const arp::agvc::UnitConfig& uc = p.units.at(u);
            printUtf8(stdout,
                      QStringLiteral(
                          "    unit[%1] unitId=%2 name=%3 kind=%4 enabled=%5 priority=%6 "
                          "p=[%7,%8] q=[%9,%10]\n")
                          .arg(u)
                          .arg(uc.unitId)
                          .arg(uc.name)
                          .arg(static_cast<int>(uc.kind))
                          .arg(uc.enabled ? 1 : 0)
                          .arg(uc.priority)
                          .arg(uc.pMin, 0, 'g', 6)
                          .arg(uc.pMax, 0, 'g', 6)
                          .arg(uc.qMin, 0, 'g', 6)
                          .arg(uc.qMax, 0, 'g', 6));
        }
    }
    if (filterObjectId > 0 && shown == 0) {
        printError(QStringLiteral("未找到调节对象 AGVCADJUSTOBJID=%1").arg(filterObjectId));
        return arp::core::kExitFailure;
    }
    return arp::core::kExitOk;
}

int runSetParamMode(const QString& assignment, const QString& dbConfig, qint64 objectId,
                    const QString& opName)
{
    if (dbConfig.isEmpty() || objectId <= 0) {
        printError(QStringLiteral("--set-param 需要指定 --db-config 和正整数 --object-id"));
        return arp::core::kExitUsage;
    }
    const int eqPos = assignment.indexOf(QLatin1Char('='));
    if (eqPos <= 0) {
        printError(QStringLiteral("--set-param 格式应为 <参数名>=<值>"));
        return arp::core::kExitUsage;
    }
    const QString key = assignment.left(eqPos).trimmed();
    const QString val = assignment.mid(eqPos + 1).trimmed();

    arp::db::Database db;
    QString err;
    if (!db.loadFromIni(dbConfig, &err) || !db.open(&err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    qint64 version = 0;
    if (!arp::agvc::AgvcStore::updateParamField(&db, objectId, key, val, opName, &version, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    arp::agvc::ObjectPackage updated;
    if (!arp::agvc::AgvcStore::loadObjectById(&db, objectId, &updated, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("UPDATED object=%1 %2=%3 version=%4 crc32=0x%5\n")
                  .arg(objectId)
                  .arg(key, val)
                  .arg(version)
                  .arg(QString::number(updated.crc32, 16).rightJustified(8, QLatin1Char('0'))));
    return arp::core::kExitOk;
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char* argv[])
{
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

    arp::core::Cli cli(kProgramName, "用法：arp_service --module arp_mod_agvc -- [选项]");
    cli.addOption("instance", true, "实时库实例名（运行模式必填）。");
    cli.addOption("db-config", true, "数据库连接配置文件（database.ini）。");
    cli.addOption("redundant", false, "双机冗余模式（非有效主机租约一律按备机跟踪，绝不发令）。");
    cli.addOption("tick-ms", true, "控制节拍毫秒数，缺省 200。");
    cli.addOption("run-for-ms", true, "运行指定毫秒后退出，0 为常驻，缺省 0。");
    cli.addOption("validate-package", true, "离线校验加密 .arpctl 策略包并退出。");
    cli.addOption("import-package", true, "校验并单事务发布加密 .arpctl 策略包到配置库。");
    cli.addOption("export-package", true, "从配置库导出加密 .arpctl 策略包。");
    cli.addOption("show-config", false, "打印配置库中的 AGVC 关系配置并退出。");
    cli.addOption("set-param", true, "在线修改单个 AGVC 配置参数（格式：键=值）并记改库日志。");
    cli.addOption("object-id", true, "操作指定调节对象的 AGVCADJUSTOBJID。");
    cli.addOption("operator", true, "写入在线改库日志的操作人名。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const QString dbConfig = QString::fromStdString(cli.value("db-config"));
    if (cli.has("validate-package")) {
        return runValidateMode(QString::fromStdString(cli.value("validate-package")), dbConfig);
    }
    if (cli.has("import-package")) {
        return runImportMode(QString::fromStdString(cli.value("import-package")), dbConfig,
                             QString::fromStdString(cli.value("operator")));
    }
    if (cli.has("export-package")) {
        bool ok = false;
        const qint64 objId = QString::fromStdString(cli.value("object-id")).toLongLong(&ok);
        if (!ok || objId <= 0) {
            printError(QStringLiteral("--object-id 需要正整数"));
            return arp::core::kExitUsage;
        }
        return runExportMode(QString::fromStdString(cli.value("export-package")), dbConfig, objId);
    }
    if (cli.has("show-config")) {
        qint64 objId = 0;
        if (cli.has("object-id")) {
            bool ok = false;
            objId = QString::fromStdString(cli.value("object-id")).toLongLong(&ok);
            if (!ok || objId <= 0) {
                printError(QStringLiteral("--object-id 需要正整数"));
                return arp::core::kExitUsage;
            }
        }
        return runShowConfigMode(dbConfig, objId);
    }
    if (cli.has("set-param")) {
        bool ok = false;
        const qint64 objId = QString::fromStdString(cli.value("object-id")).toLongLong(&ok);
        if (!ok || objId <= 0) {
            printError(QStringLiteral("--object-id 需要正整数"));
            return arp::core::kExitUsage;
        }
        return runSetParamMode(QString::fromStdString(cli.value("set-param")), dbConfig, objId,
                               QString::fromStdString(cli.value("operator")));
    }

    arp::agvc::AgvcRuntimeConfig cfg;
    cfg.instanceName = QString::fromStdString(cli.value("instance"));
    cfg.dbConfigPath = dbConfig;
    cfg.redundant = cli.has("redundant");

    if (cfg.instanceName.isEmpty() || cfg.dbConfigPath.isEmpty()) {
        printError(QStringLiteral("--instance 和 --db-config 必填"));
        return arp::core::kExitUsage;
    }

    int tickMs = 200;
    if (cli.has("tick-ms")) {
        bool ok = false;
        tickMs = QString::fromStdString(cli.value("tick-ms")).toInt(&ok);
        if (!ok || tickMs < 20 || tickMs > 10000) {
            printError(QStringLiteral("--tick-ms 需要 20~10000 的整数"));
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

    arp::agvc::AgvcRuntime runtime;
    QString err;
    if (!runtime.start(cfg, &err)) {
        printError(err);
        return arp::core::kExitFailure;
    }

    printUtf8(stdout,
              QStringLiteral("arp_agvc instance=%1 objects=%2 agvcon=%3\nARP_READY\n")
                  .arg(cfg.instanceName)
                  .arg(runtime.objectCount())
                  .arg(runtime.systemAgvcOn() ? 1 : 0));

    QTimer tickTimer;
    int activeInterval = runtime.recommendedTickMs(tickMs);
    tickTimer.setInterval(activeInterval);
    QObject::connect(&tickTimer, &QTimer::timeout, [&]() {
        if (g_stopRequested != 0) {
            app.quit();
            return;
        }
        const qint64 nowUtcMs = QDateTime::currentMSecsSinceEpoch();
        const qint64 nowMonoMs = arp::rtdb::RtdbMng::monotonicNowMs();
        runtime.tick(nowUtcMs, nowMonoMs);
        const int nextInterval = runtime.recommendedTickMs(tickMs);
        if (nextInterval != activeInterval) {
            activeInterval = nextInterval;
            tickTimer.setInterval(activeInterval);
        }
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
