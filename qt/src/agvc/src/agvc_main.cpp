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
//   --object-id <对象号>         --export-package 所需的 AGVCADJUSTOBJID
//   --operator <操作人>          --import-package 写入在线改库日志的操作人名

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
    cli.addOption("object-id", true, "导出策略包时指定的 AGVCADJUSTOBJID。");
    cli.addOption("operator", true, "导入策略包时写入在线改库日志的操作人名。");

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
