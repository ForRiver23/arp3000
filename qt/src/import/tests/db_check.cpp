/* 导入写库自检：经 arp_db_sqlite 在临时库上跑导入会话的真实写入。
 * 用法：arp_import_db_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 * 数据全部是合成的，只写进临时库。 */

#include "import_allowed_tables.h"
#include "import_db_backend.h"
#include "import_document.h"
#include "import_row.h"
#include "import_session.h"

#include "arp/db/database.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QList>
#include <QString>

#include <cstdio>
#include <iostream>
#include <string>
#include <vector>

namespace {

int g_failed = 0;

void expect(bool ok, const char *name)
{
    if (!ok) {
        std::fprintf(stderr, "失败: %s\n", name);
        ++g_failed;
    }
}

void expectStep(bool ok, const char *name, const QString &error)
{
    if (!ok && !error.isEmpty()) {
        std::fprintf(stderr, "%s\n", error.toUtf8().constData());
    }
    expect(ok, name);
}

/* 合成单元型号，写满 CFGUNITMODEL 的非空列。 */
arp::import::ImportRow unitRow(int id, const QString &name)
{
    arp::import::ImportRow row(arp::import::AllowedTable::CfgUnitModel);
    row.setValue(QLatin1String("UNITMODELID"), id);
    row.setValue(QLatin1String("UNITMODELNAME"), name);
    row.setValue(QLatin1String("BHEVENTTERMINALSTART"), 1);
    row.setValue(QLatin1String("BHSELFTERMINALSTART"), 1);
    row.setValue(QLatin1String("UNITTYPE"), 1);
    row.setValue(QLatin1String("SUPPORTOPERPROP"), 1);
    row.setValue(QLatin1String("VIRTUALFLAG"), 0);
    row.setValue(QLatin1String("COMPANYNAME"), QString::fromUtf8("合成厂家"));
    return row;
}

int countUnits(arp::db::Database &db)
{
    QList<arp::DbRow> rows;
    QString error;
    if (!db.queryRows(QLatin1String("SELECT COUNT(*) FROM \"CFGUNITMODEL\""), QList<arp::DbParam>(), &rows, &error)
        || rows.isEmpty()) {
        return -1;
    }
    return rows.at(0).at(0).text().toInt();
}

QString unitName(arp::db::Database &db, int id)
{
    QList<arp::DbParam> params;
    params.append(arp::DbParam::integerParam(id));
    QList<arp::DbRow> rows;
    QString error;
    if (!db.queryRows(QLatin1String("SELECT \"UNITMODELNAME\" FROM \"CFGUNITMODEL\" WHERE \"UNITMODELID\" = ?"),
                      params, &rows, &error)
        || rows.isEmpty()) {
        return QLatin1String("<无>");
    }
    return rows.at(0).at(0).text();
}

}  // namespace

int main(int argc, char **argv)
{
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(std::string("arp_import_db_check"),
                       std::string("用法：arp_import_db_check <驱动路径> <01_schema.sql>"));
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const std::vector<std::string> &rest = cli.positional();
    if (rest.size() < 2) {
        cli.printHelp(std::cerr);
        return arp::core::kExitUsage;
    }
    QCoreApplication app(argc, argv);
    const QString driverPath = QString::fromUtf8(rest.at(0).c_str());
    const QString schemaPath = QString::fromUtf8(rest.at(1).c_str());
    const QString base = QDir::tempPath() + QLatin1String("/arp-import-db-")
        + QString::number(QCoreApplication::applicationPid());
    const QString dbPath = base + QLatin1String(".db");
    const QString iniPath = base + QLatin1String(".ini");
    QFile::remove(dbPath);
    QFile::remove(iniPath);

    QFile ini(iniPath);
    if (!ini.open(QIODevice::WriteOnly)) {
        std::fprintf(stderr, "无法写入临时配置\n");
        return 1;
    }
    ini.write(QString::fromLatin1("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                  .arg(driverPath, dbPath)
                  .toUtf8());
    ini.close();

    QString error;
    {
        arp::db::Database db;
        int statements = 0;
        expectStep(db.loadFromIni(iniPath, &error) && db.open(&error) && db.execScript(schemaPath, &statements, &error),
                   "建库", error);
        db.close();
    }

    arp::db::Database db;
    expectStep(db.loadFromIni(iniPath, &error) && db.open(&error), "打开临时库", error);

    arp::import::ImportSession session;
    expectStep(session.connectDb(&db, &error), "会话接上真实库", error);
    expect(session.backend()->kind() == arp::import::ImportDbBackendKind::ArpDb, "后端是 arp::db::Database");

    arp::import::ImportDocument first;
    first.appendRow(unitRow(1, QString::fromUtf8("合成单元一")));
    first.appendRow(unitRow(2, QString::fromUtf8("合成单元二")));
    expectStep(session.applyDocument(first, &error), "文档两行写入", error);
    expect(countUnits(db) == 2, "写入后有 2 行");

    arp::import::ImportDocument update;
    update.appendRow(unitRow(1, QString::fromUtf8("合成单元一改")));
    expectStep(session.applyDocument(update, &error), "同主键更新", error);
    expect(countUnits(db) == 2 && unitName(db, 1) == QString::fromUtf8("合成单元一改"),
           "更新后行数不变且值已改");

    arp::import::ImportDbBackend *backend = session.backend();
    expectStep(backend->beginTransaction(&error), "开始事务", error);
    expectStep(backend->upsertRow(unitRow(3, QString::fromUtf8("合成单元三")), &error), "事务内写入", error);
    backend->rollback();
    expect(countUnits(db) == 2, "回滚后没有第 3 行");

    arp::import::ImportDocument broken;
    broken.appendRow(unitRow(4, QString::fromUtf8("合成单元四")));
    arp::import::ImportRow noKey = unitRow(5, QString::fromUtf8("合成单元五"));
    noKey.setValue(QLatin1String("UNITMODELID"), QString());
    broken.appendRow(noKey);
    expect(!session.applyDocument(broken, &error), "主键为空的文档被拒绝");
    expect(countUnits(db) == 2 && unitName(db, 4) == QLatin1String("<无>"), "失败的文档整体回滚");

    const QString tricky = QString::fromUtf8("合成'单元\"; DROP TABLE CFGUNITMODEL; --");
    arp::import::ImportDocument odd;
    odd.appendRow(unitRow(6, tricky));
    expectStep(session.applyDocument(odd, &error), "特殊字符文档写入", error);
    expect(unitName(db, 6) == tricky, "特殊字符原样读回");
    expect(countUnits(db) == 3, "表还在且有 3 行");

    session.disconnectDb();
    expect(session.backend()->kind() == arp::import::ImportDbBackendKind::Memory, "断开后回到内存假库");
    db.close();
    QFile::remove(dbPath);
    QFile::remove(iniPath);

    if (g_failed == 0) {
        std::printf("IMPORT_DB_CHECK_OK\n");
        return 0;
    }
    std::fprintf(stderr, "导入写库自检失败 %d 项\n", g_failed);
    return 1;
}
