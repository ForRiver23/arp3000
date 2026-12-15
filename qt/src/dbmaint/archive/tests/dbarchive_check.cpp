/*
 * arp_dbmaint_dbarchive_check：命令行程序 arp_dbarchive 的自检（SQLite 实跑）。
 *
 * 用法：arp_dbmaint_dbarchive_check <arp_dbarchive> <arp_db_sqlite 驱动> <01_schema.sql>
 *
 * 核对 --help、--version、用法错误的返回码和错误格式；在临时库上 --backup（给目录时自动取名）、
 * --list、--verify、--to-csv、改库后 --restore（覆盖前自动备份）恢复回来；改坏的文件校验失败。
 * 数据是合成的。返回 0 表示通过。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/package_service.h"

#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStringList>
#include <QTemporaryDir>

#include <cstdio>

namespace {

const char kProgram[] = "arp_dbmaint_dbarchive_check";

int g_checks = 0;
int g_failures = 0;

void expect(bool ok, const QString &label) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "%s: 不通过: %s\n", kProgram, label.toUtf8().constData());
    }
}

struct Result {
    int code = -1;
    QString out;
    QString err;
};

QString g_tool;

Result runTool(const QStringList &args) {
    QProcess process;
    process.start(g_tool, args);
    Result result;
    if (!process.waitForFinished(120000)) {
        process.kill();
        return result;
    }
    result.code = process.exitStatus() == QProcess::NormalExit ? process.exitCode() : -1;
    result.out = QString::fromUtf8(process.readAllStandardOutput());
    result.err = QString::fromUtf8(process.readAllStandardError());
    return result;
}

QStringList backupsIn(const QString &dir) {
    return QDir(dir).entryList(QStringList() << QStringLiteral("*.arpbak"), QDir::Files, QDir::Name);
}

QString siteName(arp::db::Database *db) {
    QList<arp::DbRow> rows;
    QString error;
    db->queryRows(QStringLiteral("SELECT SITENAME FROM CFGSITE WHERE SITEID = 1"), QList<arp::DbParam>(), &rows, &error);
    return rows.isEmpty() ? QString() : rows.first().first().text();
}

int run(const QString &driver, const QString &schema) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::fprintf(stderr, "%s: 无法创建临时目录\n", kProgram);
        return 1;
    }
    Result help = runTool(QStringList() << QStringLiteral("--help"));
    expect(help.code == 0 && help.out.contains(QStringLiteral("用法")), QStringLiteral("--help 返回 0 并输出用法"));
    Result version = runTool(QStringList() << QStringLiteral("--version"));
    expect(version.code == 0 && version.out.startsWith(QStringLiteral("arp_dbarchive")), QStringLiteral("--version"));
    Result none = runTool(QStringList());
    expect(none.code == 2 && none.err.startsWith(QStringLiteral("arp_dbarchive: ")),
           QStringLiteral("没有动作时返回 2，错误写「程序名: 内容」：") + none.err);

    const QString dbPath = dir.filePath(QStringLiteral("cli.sqlite"));
    const QString ini = dir.filePath(QStringLiteral("cli.ini"));
    QFile file(ini);
    file.open(QIODevice::WriteOnly);
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n").arg(driver, dbPath).toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    if (!db.loadFromIni(ini, &error) || !db.open(&error) || !db.execScript(schema, nullptr, &error) ||
        !db.exec(QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '合成命令行站', 1)"), &error)) {
        std::fprintf(stderr, "%s: 建库失败: %s\n", kProgram, error.toUtf8().constData());
        return 1;
    }
    const QString backups = dir.filePath(QStringLiteral("backups"));
    QDir().mkpath(backups);
    Result backup = runTool(QStringList() << QStringLiteral("--db-config") << ini << QStringLiteral("--backup") << backups
                                          << QStringLiteral("--note") << QStringLiteral("定时"));
    expect(backup.code == 0 && backupsIn(backups).size() == 1 &&
               backupsIn(backups).first().startsWith(QStringLiteral("cli-")),
           QStringLiteral("--backup 给目录时自动取名：") + backup.err);
    const QString archive = QDir(backups).filePath(backupsIn(backups).value(0));
    Result list = runTool(QStringList() << QStringLiteral("--list") << archive);
    expect(list.code == 0 && list.out.contains(QStringLiteral("CFGSITE\t1")) && list.out.contains(QStringLiteral("定时")),
           QStringLiteral("--list 列出表、行数和备注"));
    Result verify = runTool(QStringList() << QStringLiteral("--verify") << archive);
    expect(verify.code == 0, QStringLiteral("--verify：") + verify.err);
    const QString csv = dir.filePath(QStringLiteral("site.csv"));
    Result toCsv = runTool(QStringList() << QStringLiteral("--to-csv") << QStringLiteral("CFGSITE") << QStringLiteral("--input")
                                         << archive << QStringLiteral("--output") << csv);
    QFile csvFile(csv);
    csvFile.open(QIODevice::ReadOnly);
    expect(toCsv.code == 0 && QString::fromUtf8(csvFile.readAll()).contains(QStringLiteral("合成命令行站")),
           QStringLiteral("--to-csv 不接库转出 CSV：") + toCsv.err);

    db.exec(QStringLiteral("UPDATE CFGSITE SET SITENAME = '改过' WHERE SITEID = 1"), &error);
    db.close();
    Result noSafety = runTool(QStringList() << QStringLiteral("--db-config") << ini << QStringLiteral("--restore") << archive);
    expect(noSafety.code == 2, QStringLiteral("--restore 不给自动备份位置时是用法错误"));
    Result restore = runTool(QStringList() << QStringLiteral("--db-config") << ini << QStringLiteral("--restore") << archive
                                           << QStringLiteral("--safety-backup") << dir.filePath(QStringLiteral("safety.arpbak")));
    expect(restore.code == 0 && QFile::exists(dir.filePath(QStringLiteral("safety.arpbak"))),
           QStringLiteral("--restore 先自动备份再恢复：") + restore.err);
    if (db.open(&error)) {
        expect(siteName(&db) == QStringLiteral("合成命令行站"), QStringLiteral("恢复后改动回来"));

        // SEAM-04 端到端回归：双厂站 AGVC 4 表按单站导出数据包，经 arp_dbarchive 命令行校验/列清单/转 CSV，
        // 再单站替换导入目标库，验证目标站 4 张 AGVC 表完整保留、另一站完全不受影响。
        const bool seededAgvc =
            db.exec(QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (2, '合成命令行二站', 1)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO AGVCADJUSTOBJ (AGVCADJUSTOBJID, AGVCADJUSTOBJNAME, AGVCSITEID) VALUES (10, '一站AGVC', 1)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO AGVCADJUSTOBJ (AGVCADJUSTOBJID, AGVCADJUSTOBJNAME, AGVCSITEID) VALUES (20, '二站AGVC', 2)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCPARAM (AGVCADJUSTOBJID, SITENAME, REMOTEMODE) VALUES (10, '合成命令行站', 1)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCPARAM (AGVCADJUSTOBJID, SITENAME, REMOTEMODE) VALUES (20, '合成命令行二站', 1)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCUNIT (ID, AGVCADJUSTOBJID, SEQNO, UNITID, UNITNAME) VALUES (101, 10, 1, 1, '一站机组')"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCUNIT (ID, AGVCADJUSTOBJID, SEQNO, UNITID, UNITNAME) VALUES (201, 20, 1, 2, '二站机组')"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCVIRTUAL (AGVCADJUSTOBJID, VIRTUALUNITID) VALUES (10, 810)"), &error) &&
            db.exec(QStringLiteral("INSERT INTO CFGAGVCVIRTUAL (AGVCADJUSTOBJID, VIRTUALUNITID) VALUES (20, 820)"), &error);
        expect(seededAgvc, QStringLiteral("写入双厂站 AGVC 夹具：") + error);

        const QString sitePkg = dir.filePath(QStringLiteral("site1.arpdat"));
        arp::dbmaint::PackageScope siteScope;
        siteScope.kind = arp::dbmaint::PackageScopeKind::Site;
        siteScope.siteId = 1;
        expect(arp::dbmaint::exportPackage(&db, sitePkg, siteScope, QStringLiteral("单站AGVC"), nullptr, nullptr, &error),
               QStringLiteral("导出厂站 1 数据包：") + error);

        const Result pkgList = runTool(QStringList() << QStringLiteral("--list") << sitePkg);
        const Result pkgVerify = runTool(QStringList() << QStringLiteral("--verify") << sitePkg);
        const QString agvcUnitCsv = dir.filePath(QStringLiteral("agvc_unit.csv"));
        const Result pkgCsv = runTool(QStringList() << QStringLiteral("--to-csv") << QStringLiteral("CFGAGVCUNIT")
                                                    << QStringLiteral("--input") << sitePkg
                                                    << QStringLiteral("--output") << agvcUnitCsv);
        QFile agvcCsvFile(agvcUnitCsv);
        agvcCsvFile.open(QIODevice::ReadOnly);
        const QString agvcCsvText = QString::fromUtf8(agvcCsvFile.readAll());
        expect(pkgList.code == 0 && pkgVerify.code == 0 && pkgCsv.code == 0 &&
                   pkgList.out.contains(QStringLiteral("AGVCADJUSTOBJ\t1")) &&
                   pkgList.out.contains(QStringLiteral("CFGAGVCPARAM\t1")) &&
                   pkgList.out.contains(QStringLiteral("CFGAGVCUNIT\t1")) &&
                   pkgList.out.contains(QStringLiteral("CFGAGVCVIRTUAL\t1")) &&
                   agvcCsvText.contains(QStringLiteral("一站机组")) &&
                   !agvcCsvText.contains(QStringLiteral("二站机组")),
               QStringLiteral("arp_dbarchive 识别单站数据包内 4 张 AGVC 表且不含二站数据"));

        db.exec(QStringLiteral("DELETE FROM CFGAGVCVIRTUAL WHERE AGVCADJUSTOBJID = 10"), &error);
        db.exec(QStringLiteral("DELETE FROM CFGAGVCUNIT WHERE AGVCADJUSTOBJID = 10"), &error);
        db.exec(QStringLiteral("DELETE FROM CFGAGVCPARAM WHERE AGVCADJUSTOBJID = 10"), &error);
        db.exec(QStringLiteral("DELETE FROM AGVCADJUSTOBJ WHERE AGVCADJUSTOBJID = 10"), &error);
        db.exec(QStringLiteral("UPDATE CFGAGVCUNIT SET UNITNAME = '二站机组保留' WHERE ID = 201"), &error);
        expect(arp::dbmaint::importPackage(&db, sitePkg, arp::dbmaint::ConflictPolicy::Replace, nullptr, nullptr, &error),
               QStringLiteral("按单站替换导入 AGVC 数据包：") + error);

        QList<arp::DbRow> u1;
        QList<arp::DbRow> u2;
        QList<arp::DbRow> p1;
        QList<arp::DbRow> v1;
        db.queryRows(QStringLiteral("SELECT UNITNAME FROM CFGAGVCUNIT WHERE ID = 101"), QList<arp::DbParam>(), &u1, &error);
        db.queryRows(QStringLiteral("SELECT UNITNAME FROM CFGAGVCUNIT WHERE ID = 201"), QList<arp::DbParam>(), &u2, &error);
        db.queryRows(QStringLiteral("SELECT COUNT(*) FROM CFGAGVCPARAM WHERE AGVCADJUSTOBJID IN (10, 20)"),
                     QList<arp::DbParam>(), &p1, &error);
        db.queryRows(QStringLiteral("SELECT COUNT(*) FROM CFGAGVCVIRTUAL WHERE AGVCADJUSTOBJID IN (10, 20)"),
                     QList<arp::DbParam>(), &v1, &error);
        expect(!u1.isEmpty() && u1.first().first().text() == QStringLiteral("一站机组") &&
                   !u2.isEmpty() && u2.first().first().text() == QStringLiteral("二站机组保留") &&
                   !p1.isEmpty() && p1.first().first().toInteger(0) == 2 &&
                   !v1.isEmpty() && v1.first().first().toInteger(0) == 2,
               QStringLiteral("导入替换后一站 4 张 AGVC 表完整恢复，二站 AGVC 表完全不受影响"));
        db.close();
    }

    QFile damaged(archive);
    damaged.open(QIODevice::ReadWrite);
    QByteArray bytes = damaged.readAll();
    bytes[bytes.size() / 2] = static_cast<char>(bytes.at(bytes.size() / 2) ^ 0x33);
    damaged.seek(0);
    damaged.write(bytes);
    damaged.close();
    Result bad = runTool(QStringList() << QStringLiteral("--verify") << archive);
    expect(bad.code == 1 && bad.err.startsWith(QStringLiteral("arp_dbarchive: ")),
           QStringLiteral("改坏的文件 --verify 返回 1：") + bad.err);

    if (g_failures > 0) {
        std::fprintf(stderr, "%s: %d 项失败，共 %d 项\n", kProgram, g_failures, g_checks);
        return 1;
    }
    std::printf("%s: %d 项核对通过\n", kProgram, g_checks);
    return 0;
}

}  // namespace

int main(int argc, char **argv) {
    arp::core::Cli cli(kProgram, "用法：arp_dbmaint_dbarchive_check <arp_dbarchive> <SQLite 驱动> <01_schema.sql>\n"
                                 "核对命令行程序 arp_dbarchive 的备份、列出、校验、转 CSV、恢复。");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.positional().size() != 3) {
        std::fprintf(stderr, "%s: 需要 3 个参数，用 --help 查看用法\n", kProgram);
        return arp::core::kExitUsage;
    }
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    g_tool = args.at(args.size() - 3);
    return run(args.at(args.size() - 2), args.at(args.size() - 1));
}
