/* 导入写库自检：经 arp_db_sqlite 在临时库上跑导入会话的真实写入。
 * 用法：arp_import_db_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 * 数据全部是合成的，只写进临时库。另把内置示例按默认映射校验并真的导入一次，核对各表行数和关键列；
 * 再核对校验能定位到行和列（必填列没有值、数值列不是数），目标表没有的列只提示、不写；
 * 最后核对映射生效：改名的列按映射写进各表，通用编号列、名称列按表换，映射为空的列不导入。 */

#include "column_mapper.h"
#include "csv_parser.h"
#include "import_allowed_tables.h"
#include "import_db_backend.h"
#include "import_document.h"
#include "import_row.h"
#include "import_session.h"
#include "mapping_validator.h"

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

QString cellOf(arp::db::Database &db, const QString &sql)
{
    QList<arp::DbRow> rows;
    QString error;
    if (!db.queryRows(sql, QList<arp::DbParam>(), &rows, &error) || rows.isEmpty() || rows.first().isEmpty()) {
        return QLatin1String("<无>");
    }
    return rows.first().first().isNull() ? QLatin1String("<空>") : rows.first().first().text();
}

int countOf(arp::db::Database &db, const char *table)
{
    return cellOf(db, QStringLiteral("SELECT COUNT(*) FROM \"%1\"").arg(QLatin1String(table))).toInt();
}

arp::import::MappingValidationResult validateWithDefaults(const arp::import::ImportDocument &document)
{
    arp::import::ColumnMapper mapper;
    mapper.setSourceColumns(document.sourceColumns());
    mapper.suggestDefaults(arp::import::AllowedTable::RtAnalog);
    return arp::import::MappingValidator::validate(document, mapper);
}

/* 内置示例：按默认映射校验通过（没有错误、没有提示），真的导入五张点表，行数和关键列对得上；
 * 没给的列取表的缺省值。 */
void checkBuiltInSample(arp::db::Database &db, arp::import::ImportSession *session)
{
    arp::import::ImportDocument sample;
    QString error;
    expectStep(arp::import::CsvParser::parseFile(QStringLiteral(":/import/samples/demo_points.csv"), &sample,
                                                &error),
               "读内置示例", error);
    expect(sample.rows().size() == 7, "内置示例 7 行");
    const arp::import::MappingValidationResult result = validateWithDefaults(sample);
    if (!result.ok || !result.warnings.isEmpty()) {
        std::fprintf(stderr, "%s\n", (result.errors + result.warnings).join(QLatin1Char('\n')).toUtf8().constData());
    }
    expect(result.ok && result.errors.isEmpty() && result.warnings.isEmpty(), "内置示例按默认映射校验通过");
    expectStep(session->applyDocument(sample, &error), "内置示例真的导入", error);
    expect(countOf(db, "RTANALOG") == 2 && countOf(db, "RTDIGITAL") == 2 && countOf(db, "RTCONTROL") == 1
               && countOf(db, "RTPOWER") == 1 && countOf(db, "ARPSET") == 1,
           "五张点表的行数是 2、2、1、1、1");
    expect(cellOf(db, QStringLiteral("SELECT YCSIGNALNAME FROM RTANALOG WHERE YCSIGNALID = 90001"))
                   == QString::fromUtf8("示例间隔 A 相电流")
               && cellOf(db, QStringLiteral("SELECT ALARMTOP FROM RTANALOG WHERE YCSIGNALID = 90001")).toDouble()
                      == 600.0
               && cellOf(db, QStringLiteral("SELECT UNITLOGICID FROM RTANALOG WHERE YCSIGNALID = 90002")).toInt()
                      == -1,
           "遥测的名称、限值和缺省值");
    expect(cellOf(db, QStringLiteral("SELECT YXSIGNALNAME FROM RTDIGITAL WHERE YXSIGNALID = 90102"))
                   == QString::fromUtf8("示例保护动作")
               && cellOf(db, QStringLiteral("SELECT TRIPPOINTID FROM RTCONTROL WHERE CTRLSIGNALID = 90201")).toInt()
                      == 2
               && cellOf(db, QStringLiteral("SELECT MAXVALUE FROM RTPOWER WHERE YMSIGNALID = 90301")).toDouble()
                      == 99999999.0
               && cellOf(db, QStringLiteral("SELECT YSSIGNALNAME FROM ARPSET WHERE YSSIGNALID = 90401"))
                      == QString::fromUtf8("示例有功设定"),
           "遥信、遥控、遥脉、遥设的关键列");
}

/* 校验按目标表查：必填列没有值、数值列不是数都报到行和列；目标表没有的列只提示「不导入」，导入时不写。 */
void checkValidation(arp::db::Database &db, arp::import::ImportSession *session)
{
    arp::import::ImportRow bad(arp::import::AllowedTable::RtDigital);
    bad.setValue(QLatin1String("SIGNAL_TYPE"), QLatin1String("YX"));
    bad.setValue(QLatin1String("YXSIGNALID"), QLatin1String("90110"));
    bad.setValue(QLatin1String("POINTID"), QLatin1String("abc"));
    bad.setValue(QLatin1String("ALARMTOP"), QLatin1String("5"));
    arp::import::ImportDocument broken;
    broken.setSourceColumns(QStringList() << QLatin1String("SIGNAL_TYPE") << QLatin1String("YXSIGNALID")
                                          << QLatin1String("POINTID") << QLatin1String("ALARMTOP"));
    broken.appendRow(bad);
    const arp::import::MappingValidationResult result = validateWithDefaults(broken);
    const QString errors = result.errors.join(QLatin1Char('\n'));
    expect(!result.ok && errors.contains(QString::fromUtf8("第 1 行（遥信）：必填列 YXSIGNALNAME 没有值"))
               && errors.contains(QString::fromUtf8("第 1 行（遥信）：列 POINTID 的值「abc」不是数"))
               && !errors.contains(QLatin1String("SIGNAL_TYPE")),
           "必填列和数值列的问题定位到行和列");
    expect(result.warnings.join(QLatin1Char('\n')).contains(QString::fromUtf8("遥信：ALARMTOP 这些列不导入")),
           "目标表没有的列提示不导入");

    /* 一行齐全的遥信多带一列遥测的限值：导入成功，那一列不写。 */
    arp::import::ImportDocument sample;
    QString error;
    expectStep(arp::import::CsvParser::parseFile(QStringLiteral(":/import/samples/demo_points.csv"), &sample,
                                                &error),
               "再读内置示例", error);
    arp::import::ImportRow digital = sample.rows().at(2);
    digital.setValue(QLatin1String("YXSIGNALID"), QLatin1String("90120"));
    digital.setValue(QLatin1String("ALARMTOP"), QLatin1String("5"));
    arp::import::ImportDocument one;
    one.appendRow(digital);
    expectStep(session->applyDocument(one, &error), "带目标表没有的列也能导入", error);
    expect(countOf(db, "RTDIGITAL") == 3, "多出的那一列没写，遥信多一行");
}

/* 映射生效：示例的编号列、名称列改叫「编号」「名称」，映射到通用的
 * SIGNALID、SIGNALNAME，按每行所去的表
 * 换成该表的编号列、名称列；「备注」映射为空、不导入。校验通过、没有提示，按映射改过的行真的导入。
 * 再核对两个源列写同一个目标列且值不同时，校验报到行。 */
void checkMapping(arp::db::Database &db, arp::import::ImportSession *session)
{
    arp::import::ImportDocument sample;
    QString error;
    expectStep(arp::import::CsvParser::parseFile(QStringLiteral(":/import/samples/demo_points.csv"),
                                                 &sample, &error),
               "映射用的内置示例", error);
    const QStringList idColumns = QStringList()
                                  << QLatin1String("YCSIGNALID") << QLatin1String("YXSIGNALID")
                                  << QLatin1String("CTRLSIGNALID") << QLatin1String("YMSIGNALID")
                                  << QLatin1String("YSSIGNALID");
    const QStringList nameColumns =
        QStringList() << QLatin1String("YCSIGNALNAME") << QLatin1String("YXSIGNALNAME")
                      << QLatin1String("CTRLSIGNALNAME") << QLatin1String("YMSIGNALNAME")
                      << QLatin1String("YSSIGNALNAME");
    const QString idHeader = QString::fromUtf8("编号");
    const QString nameHeader = QString::fromUtf8("名称");
    const QString noteHeader = QString::fromUtf8("备注");
    QStringList headers;
    const QStringList original = sample.sourceColumns();
    for (int i = 0; i < original.size(); ++i) {
        const QString column = original.at(i).trimmed();
        const QString renamed = idColumns.contains(column)     ? idHeader
                                : nameColumns.contains(column) ? nameHeader
                                                               : column;
        if (!headers.contains(renamed)) {
            headers << renamed;
        }
    }
    headers << noteHeader;

    arp::import::ImportDocument renamedDoc;
    renamedDoc.setSourceColumns(headers);
    const QList<arp::import::ImportRow> rows = sample.rows();
    for (int r = 0; r < rows.size(); ++r) {
        arp::import::ImportRow row(rows.at(r).targetTable());
        const QStringList columns = rows.at(r).columnNames();
        for (int c = 0; c < columns.size(); ++c) {
            const QString &column = columns.at(c);
            const QVariant value = rows.at(r).value(column);
            if (idColumns.contains(column)) {
                if (!value.toString().trimmed().isEmpty()) {
                    row.setValue(idHeader, QString::number(value.toLongLong() + 1000));
                }
            } else if (nameColumns.contains(column)) {
                if (!value.toString().trimmed().isEmpty()) {
                    row.setValue(nameHeader, value);
                }
            } else {
                row.setValue(column, value);
            }
        }
        row.setValue(noteHeader, QString::fromUtf8("不导入的备注"));
        renamedDoc.appendRow(row);
    }

    arp::import::ColumnMapper mapper;
    mapper.setSourceColumns(renamedDoc.sourceColumns());
    mapper.suggestDefaults(arp::import::AllowedTable::RtAnalog);
    mapper.setMapping(idHeader, QLatin1String("SIGNALID"));
    mapper.setMapping(nameHeader, QLatin1String("SIGNALNAME"));
    mapper.setMapping(noteHeader, QString());
    const arp::import::MappingValidationResult result =
        arp::import::MappingValidator::validate(renamedDoc, mapper);
    if (!result.ok || !result.warnings.isEmpty()) {
        std::fprintf(
            stderr, "%s\n",
            (result.errors + result.warnings).join(QLatin1Char('\n')).toUtf8().constData());
    }
    expect(result.ok && result.warnings.isEmpty(), "改名的列按映射校验通过，映射为空的列不提示");
    expect(!renamedDoc.rows().at(2).hasColumn(QLatin1String("YXSIGNALNAME")),
           "原始行里没有遥信名称列");

    const int analogBefore = countOf(db, "RTANALOG");
    const int digitalBefore = countOf(db, "RTDIGITAL");
    expectStep(session->applyDocument(mapper.mapDocument(renamedDoc, nullptr), &error),
               "按映射改过的行导入", error);
    expect(countOf(db, "RTANALOG") == analogBefore + 2
               && countOf(db, "RTDIGITAL") == digitalBefore + 2,
           "按映射导入的遥测、遥信行数");
    expect(cellOf(db, QStringLiteral("SELECT YCSIGNALNAME FROM RTANALOG WHERE YCSIGNALID = 91001"))
                   == QString::fromUtf8("示例间隔 A 相电流")
               && cellOf(db, QStringLiteral(
                                 "SELECT YXSIGNALNAME FROM RTDIGITAL WHERE YXSIGNALID = 91102"))
                      == QString::fromUtf8("示例保护动作")
               && cellOf(db,
                         QStringLiteral("SELECT YSSIGNALNAME FROM ARPSET WHERE YSSIGNALID = 91401"))
                      == QString::fromUtf8("示例有功设定"),
           "通用编号列、名称列按表换成各表自己的列");

    /* 两个源列都写到同一个目标列、值不同：校验报到行。 */
    arp::import::ImportDocument clash;
    clash.setSourceColumns(QStringList() << QLatin1String("A") << QLatin1String("B"));
    arp::import::ImportRow twice = rows.at(0);
    twice.setValue(QLatin1String("A"), QString::fromUtf8("甲"));
    twice.setValue(QLatin1String("B"), QString::fromUtf8("乙"));
    clash.appendRow(twice);
    arp::import::ColumnMapper clashMapper;
    clashMapper.setSourceColumns(QStringList() << QLatin1String("A") << QLatin1String("B"));
    clashMapper.setMapping(QLatin1String("A"), QLatin1String("YCSIGNALNAME"));
    clashMapper.setMapping(QLatin1String("B"), QLatin1String("SIGNALNAME"));
    const arp::import::MappingValidationResult clashResult =
        arp::import::MappingValidator::validate(clash, clashMapper);
    expect(!clashResult.ok
               && clashResult.errors.join(QLatin1Char('\n'))
                      .contains(QString::fromUtf8("第 1 行：源列")),
           "两个源列写同一目标列且值不同时报到行");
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
    Q_INIT_RESOURCE(import_resources);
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

    checkBuiltInSample(db, &session);
    checkValidation(db, &session);
    checkMapping(db, &session);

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
