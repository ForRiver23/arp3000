/*
 * arp_dbarchive：数据库备份、恢复的命令行程序，可放进 Windows 任务计划或 cron 做定时备份。
 *
 *   arp_dbarchive --db-config <ini> --backup <文件或目录> [--scope config|all] [--note <备注>]
 *   arp_dbarchive --db-config <ini> --restore <文件> (--safety-backup <文件或目录> | --empty-target)
 *   arp_dbarchive --list <文件>
 *   arp_dbarchive --verify <文件>
 *   arp_dbarchive --to-csv <表名> --input <文件> --output <CSV 文件>
 *
 * --backup、--safety-backup 给目录时按「库名-YYYYMMDD-HHMMSS.arpbak」在目录里取名。
 * 口令只从连接配置的 password_env 指的环境变量读（ARP_DB_PASSWORD），不接受命令行口令。
 * 成功返回 0，运行失败返回 1，用法错误返回 2。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/backup_service.h"
#include "arp/dbmaint/package_service.h"
#include "arp/dbmaint/table_catalog.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QtGlobal>

#include <cstdio>
#include <string>

namespace {

const char kProgram[] = "arp_dbarchive";

int failWith(const QString &message) {
    std::fprintf(stderr, "%s: %s\n", kProgram, message.toUtf8().constData());
    return arp::core::kExitFailure;
}

int usageError(const QString &message) {
    std::fprintf(stderr, "%s: %s\n%s: 用 --help 查看用法\n", kProgram, message.toUtf8().constData(), kProgram);
    return arp::core::kExitUsage;
}

/*
 * Qt 的警告（例如解压坏数据时 qUncompress 的提示）不往终端打：错误都经返回值报告，
 * stderr 只留「程序名: 内容」一种格式。严重错误仍按这个格式输出。
 */
void quietQtMessages(QtMsgType type, const QMessageLogContext &, const QString &message) {
    if (type == QtCriticalMsg || type == QtFatalMsg) {
        std::fprintf(stderr, "%s: %s\n", kProgram, message.toUtf8().constData());
    }
}

void print(const QString &text) {
    std::printf("%s\n", text.toUtf8().constData());
}

QString option(const arp::core::Cli &cli, const char *name) {
    return QString::fromStdString(cli.value(name));
}

/* 给的是目录时在目录里按缺省名取文件名。 */
QString targetFile(const QString &given, const arp::db::Database &db) {
    if (QFileInfo(given).isDir()) {
        return QDir(given).filePath(arp::dbmaint::defaultBackupFileName(db, QDateTime::currentDateTime()));
    }
    return given;
}

bool openDatabase(const QString &ini, arp::db::Database *db, QString *error) {
    if (ini.isEmpty()) {
        *error = QString::fromUtf8("需要 --db-config 指定连接配置");
        return false;
    }
    return db->loadFromIni(ini, error) && db->open(error);
}

int runList(const QString &path) {
    arp::dbmaint::ArchiveManifest manifest;
    QString error;
    if (!arp::dbmaint::inspectArchive(path, &manifest, &error)) {
        return failWith(error);
    }
    const bool backup = manifest.purpose == arp::dbmaint::ArchivePurpose::Backup;
    print(QString::fromUtf8("用途: %1").arg(backup ? QString::fromUtf8("备份") : QString::fromUtf8("数据包")));
    print(QString::fromUtf8("时间: %1").arg(manifest.created.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
    print(QString::fromUtf8("来源库: %1").arg(manifest.sourceDriver));
    print(QString::fromUtf8("范围: %1").arg(manifest.scope.value(QStringLiteral("kind")).toString()));
    print(QString::fromUtf8("结构版本: %1%2")
              .arg(manifest.schemaVersion,
                   manifest.schemaVersion == arp::dbmaint::catalogSchemaVersion() ? QString()
                                                                                   : QString::fromUtf8("（与本程序不同）")));
    print(QString::fromUtf8("程序: %1").arg(manifest.program));
    if (!manifest.note.isEmpty()) {
        print(QString::fromUtf8("备注: %1").arg(manifest.note));
    }
    print(QString::fromUtf8("表: %1 张，行: %2").arg(manifest.tables.size()).arg(manifest.totalRows()));
    for (const arp::dbmaint::ArchiveTableInfo &table : manifest.tables) {
        print(QStringLiteral("  %1\t%2").arg(table.name).arg(table.rows));
    }
    return arp::core::kExitOk;
}

int runVerify(const QString &path) {
    QString error;
    if (!arp::dbmaint::verifyArchive(path, nullptr, &error)) {
        return failWith(error);
    }
    print(QString::fromUtf8("校验通过: %1").arg(path));
    return arp::core::kExitOk;
}

int runToCsv(const arp::core::Cli &cli) {
    const QString input = option(cli, "input");
    const QString output = option(cli, "output");
    if (input.isEmpty() || output.isEmpty()) {
        return usageError(QString::fromUtf8("--to-csv 需要 --input 和 --output"));
    }
    arp::dbmaint::ArchiveSummary summary;
    QString error;
    if (!arp::dbmaint::archiveTableToCsv(input, option(cli, "to-csv"), output, &summary, &error)) {
        return failWith(error);
    }
    print(QString::fromUtf8("已写 %1 行到 %2").arg(summary.rows).arg(output));
    return arp::core::kExitOk;
}

int runBackup(const arp::core::Cli &cli) {
    arp::dbmaint::BackupOptions options;
    const QString scope = option(cli, "scope");
    if (scope == QLatin1String("all")) {
        options.scope = arp::dbmaint::BackupScope::ConfigAndHistory;
    } else if (!scope.isEmpty() && scope != QLatin1String("config")) {
        return usageError(QString::fromUtf8("--scope 只能是 config 或 all"));
    }
    options.note = option(cli, "note");
    arp::db::Database db;
    QString error;
    if (!openDatabase(option(cli, "db-config"), &db, &error)) {
        return failWith(error);
    }
    const QString path = targetFile(option(cli, "backup"), db);
    arp::dbmaint::ArchiveSummary summary;
    if (!arp::dbmaint::backupDatabase(&db, path, options, nullptr, &summary, &error)) {
        return failWith(error);
    }
    print(QString::fromUtf8("已备份 %1 张表、%2 行到 %3").arg(summary.tables).arg(summary.rows).arg(path));
    return arp::core::kExitOk;
}

int runRestore(const arp::core::Cli &cli) {
    arp::dbmaint::RestoreOptions options;
    const bool empty = cli.has("empty-target");
    const QString safety = option(cli, "safety-backup");
    if (empty == !safety.isEmpty()) {
        return usageError(QString::fromUtf8("--restore 需要 --safety-backup（覆盖当前库前的自动备份）或 --empty-target 二者之一"));
    }
    arp::db::Database db;
    QString error;
    if (!openDatabase(option(cli, "db-config"), &db, &error)) {
        return failWith(error);
    }
    if (empty) {
        options.target = arp::dbmaint::RestoreTarget::EmptyDatabase;
    } else {
        options.safetyBackupPath = targetFile(safety, db);
    }
    arp::dbmaint::ArchiveSummary summary;
    if (!arp::dbmaint::restoreDatabase(&db, option(cli, "restore"), options, nullptr, &summary, &error)) {
        return failWith(error);
    }
    if (!summary.safetyBackupPath.isEmpty()) {
        print(QString::fromUtf8("恢复前已自动备份到 %1").arg(summary.safetyBackupPath));
    }
    print(QString::fromUtf8("已恢复 %1 张表、%2 行").arg(summary.tables).arg(summary.rows));
    return arp::core::kExitOk;
}

}  // namespace

int main(int argc, char **argv) {
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram,
                       "用法：arp_dbarchive --db-config <ini> --backup <文件或目录> [--scope config|all] [--note <备注>]\n"
                       "      arp_dbarchive --db-config <ini> --restore <文件> (--safety-backup <文件或目录> | --empty-target)\n"
                       "      arp_dbarchive --list <文件> | --verify <文件>\n"
                       "      arp_dbarchive --to-csv <表名> --input <文件> --output <CSV 文件>\n"
                       "数据库逻辑备份与恢复。口令只从连接配置里 password_env 指的环境变量读。");
    cli.addOption("db-config", true, "连接配置文件（ini）");
    cli.addOption("backup", true, "备份到这个文件；给目录时按「库名-时间.arpbak」取名");
    cli.addOption("scope", true, "备份范围：config（仅配置，缺省）或 all（配置和历史）");
    cli.addOption("note", true, "备份备注");
    cli.addOption("restore", true, "从这个备份文件恢复");
    cli.addOption("safety-backup", true, "覆盖恢复前的自动备份位置（文件或目录）");
    cli.addOption("empty-target", false, "恢复到空库（范围内的表必须为空），不做自动备份");
    cli.addOption("list", true, "列出文件的清单");
    cli.addOption("verify", true, "完整校验文件");
    cli.addOption("to-csv", true, "把文件里的这张表转成 CSV（配合 --input、--output）");
    cli.addOption("input", true, "--to-csv 读的备份文件或数据包");
    cli.addOption("output", true, "--to-csv 写的 CSV 文件");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const char *actions[] = {"backup", "restore", "list", "verify", "to-csv"};
    int chosen = 0;
    for (const char *action : actions) {
        chosen += cli.has(action) ? 1 : 0;
    }
    if (chosen != 1 || !cli.positional().empty()) {
        return usageError(QString::fromUtf8("要且只能给 --backup、--restore、--list、--verify、--to-csv 中的一项"));
    }
    qInstallMessageHandler(quietQtMessages);
    QCoreApplication app(argc, argv);
    if (cli.has("list")) {
        return runList(option(cli, "list"));
    }
    if (cli.has("verify")) {
        return runVerify(option(cli, "verify"));
    }
    if (cli.has("to-csv")) {
        return runToCsv(cli);
    }
    if (cli.has("backup")) {
        return runBackup(cli);
    }
    return runRestore(cli);
}
