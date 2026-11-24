/* 导入写库自检：经 arp_db_sqlite 在临时库上跑导入会话的真实写入。
 * 用法：arp_import_db_check <arp_db_sqlite 驱动路径> <01_schema.sql>
 * 数据全部是合成的，只写进临时库。另把内置示例按默认映射校验并真的导入一次，核对各表行数和关键列；
 * 再核对校验能定位到行和列（必填列没有值、数值列不是数），目标表没有的列只提示、不写；
 * 最后核对映射生效：改名的列按映射写进各表，通用编号列、名称列按表换，映射为空的列不导入。
 * ICD：标准写法的 ICD（DOI 在 LN、LN0 下，逻辑节点名 = 前缀 + 类 + 实例号，说明取 desc 或 dU）解析对；
 * 导两次按库里现有最大号往后编，不覆盖前一次和已有的模板；ICDFILE 存原文件字节；每次导入记一个改库版本。
 * 规约地址：同一装置里 POINTID、SEQINNODE、CPUADR/FUN/INF 重复时校验报出来，不同装置不算。 */

#include "column_mapper.h"
#include "csv_parser.h"
#include "import_allowed_tables.h"
#include "import_db_backend.h"
#include "import_document.h"
#include "import_row.h"
#include "import_session.h"
#include "mapping_validator.h"
#include "scl_parser.h"

#include "arp/db/database.h"

#include "arp/core/cli.h"
#include "arp/core/text.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QIODevice>
#include <QList>
#include <QString>
#include <QStringList>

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

const char kSyntheticIcd[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
    "  <IED name=\"PRS7\" manufacturer=\"合成厂家\" desc=\"合成保护装置\">\n"
    "    <AccessPoint name=\"S1\"><Server>\n"
    "      <LDevice inst=\"PROT\" desc=\"保护\">\n"
    "        <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T0\"><DOI name=\"Mod\" desc=\"模式\"/></LN0>\n"
    "        <LN prefix=\"I\" lnClass=\"PTOC\" inst=\"1\" lnType=\"T1\">\n"
    "          <DOI name=\"Op\"><DAI name=\"dU\"><Val>过流一段动作</Val></DAI></DOI>\n"
    "          <DOI name=\"Str\" desc=\"过流一段启动\"/>\n"
    "        </LN>\n"
    "      </LDevice>\n"
    "    </Server></AccessPoint>\n"
    "  </IED>\n"
    "</SCL>\n";

void checkIcd(arp::db::Database &db, arp::import::ImportSession *session, const QString &icdPath)
{
    QFile file(icdPath);
    expect(file.open(QIODevice::WriteOnly) && file.write(kSyntheticIcd) > 0, "写临时 ICD");
    file.close();
    arp::import::ImportDocument document;
    QString error;
    expectStep(arp::import::SclParser::parseFile(icdPath, &document, &error), "解析 ICD", error);
    const QList<arp::import::ImportRow> rows = document.rows();
    expect(rows.size() == 5, "ICD 解析出模板、逻辑设备和三个变量");
    QStringList names;
    QStringList notes;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).targetTable() == arp::import::AllowedTable::VarAssocTable61850) {
            names << rows.at(i).value(QLatin1String("MMSVARNAME")).toString();
            notes << document.note(i);
        }
    }
    expect(names == QStringList() << QLatin1String("PRS7PROT/LLN0.Mod")
                                  << QLatin1String("PRS7PROT/IPTOC1.Op")
                                  << QLatin1String("PRS7PROT/IPTOC1.Str"),
           "变量名按外层逻辑节点（前缀 + 类 + 实例号）");
    expect(notes == QStringList() << QString::fromUtf8("模式") << QString::fromUtf8("过流一段动作")
                                  << QString::fromUtf8("过流一段启动"),
           "说明取 desc，没有时取 dU");
    expect(document.previewLines(10).size() == 5
               && document.previewLines(10).at(3).contains(QLatin1String("PRS7PROT/IPTOC1.Op")),
           "预览里看得到变量名");

    const int models = countOf(db, "CFGUNITMODEL");
    const int versions = countOf(db, "CFGMODIFYINDEXLOG");
    const QString maxModel = cellOf(db, QStringLiteral("SELECT MAX(\"UNITMODELID\") FROM \"CFGUNITMODEL\""));
    expectStep(session->applyDocument(document, &error), "第一次导入 ICD", error);
    expectStep(session->applyDocument(document, &error), "第二次导入同一个 ICD", error);
    expect(countOf(db, "CFGUNITMODEL") == models + 2, "两次导入是两个新模板，没有覆盖已有的");
    expect(countOf(db, "VARASSOCTABLE61850") == 6 && countOf(db, "LDTABLE61850") == 2,
           "两次导入的变量、逻辑设备都在");
    const qint64 firstModel = maxModel.toLongLong() + 1;
    expect(cellOf(db, QStringLiteral("SELECT \"COMPANYNAME\" FROM \"CFGUNITMODEL\" WHERE \"UNITMODELID\" = %1")
                          .arg(firstModel))
               == QString::fromUtf8("合成厂家"),
           "模板号接着库里最大的往后编，厂家取 manufacturer");
    expect(cellOf(db, QStringLiteral("SELECT COUNT(*) FROM \"VARASSOCTABLE61850\" WHERE \"MODELID\" = %1")
                          .arg(firstModel + 1))
               == QLatin1String("3"),
           "第二次导入的变量挂在第二个模板下");
    QList<arp::DbRow> blob;
    QList<arp::DbParam> params;
    params << arp::DbParam::integerParam(firstModel);
    expect(db.queryRows(QLatin1String("SELECT \"ICDFILE\" FROM \"CFGUNITMODEL\" WHERE \"UNITMODELID\" = ?"),
                        params, &blob, &error)
               && !blob.isEmpty() && blob.first().first().bytes() == QByteArray(kSyntheticIcd),
           "ICDFILE 存的是原文件字节");
    expect(countOf(db, "CFGMODIFYINDEXLOG") == versions + 2, "每次导入记一个改库版本");
    expect(cellOf(db, QStringLiteral("SELECT COUNT(*) FROM \"RTMODIFYONLINE\" WHERE \"TABLENAME\" = "
                                     "'VARASSOCTABLE61850'"))
               .toInt() >= 6,
           "版本记录里有导入的变量行");
}

// 解析规则用的合成 ICD：dU 文字里有实体（字符分几段送来）、desc 只是对象名或占位词，
// 另有一个 GOOSE 接入点（G1）下的逻辑设备，MMS 客户端读不到。
const char kRulesIcd[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<SCL xmlns=\"http://www.iec.ch/61850/2003/SCL\">\n"
    "  <IED name=\"RUL\">\n"
    "    <AccessPoint name=\"S1\"><Server><LDevice inst=\"PROT\">\n"
    "      <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T0\"><ReportControl name=\"brcb\" datSet=\"ds\"/></LN0>\n"
    "      <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T1\">\n"
    "        <DOI name=\"Ind1\" desc=\"Ind1\"><DAI name=\"dU\"><Val>开入&amp;告警</Val></DAI></DOI>\n"
    "        <DOI name=\"Ind2\" desc=\"undefine\"><DAI name=\"stVal\"><Val>false</Val></DAI>"
    "<DAI name=\"dU\"><Val>合位</Val></DAI></DOI>\n"
    "      </LN>\n"
    "    </LDevice></Server></AccessPoint>\n"
    "    <AccessPoint name=\"G1\"><Server><LDevice inst=\"PIGO\">\n"
    "      <LN0 lnClass=\"LLN0\" inst=\"\" lnType=\"T0\"><GSEControl name=\"gocb\" datSet=\"dsG\"/></LN0>\n"
    "      <LN lnClass=\"GGIO\" inst=\"1\" lnType=\"T1\"><DOI name=\"Ind1\" desc=\"出口\"/></LN>\n"
    "    </LDevice></Server></AccessPoint>\n"
    "  </IED>\n"
    "</SCL>\n";

const char kTwoIeds[] =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<SCL><IED name=\"A\"/><IED name=\"B\"/></SCL>\n";

/* SCL 解析的边界：dU 分段的文字接全、desc 没信息量时取 dU、只导 MMS 服务端的逻辑设备、多个 IED 不导。 */
void checkIcdRules(const QString &path)
{
    QFile file(path);
    expect(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(kRulesIcd) > 0,
           "写解析规则用的 ICD");
    file.close();
    arp::import::ImportDocument document;
    QString error;
    expectStep(arp::import::SclParser::parseFile(path, &document, &error), "解析规则用的 ICD", error);
    QStringList lds;
    QStringList vars;
    QStringList notes;
    const QList<arp::import::ImportRow> rows = document.rows();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).targetTable() == arp::import::AllowedTable::LdTable61850) {
            lds << rows.at(i).value(QLatin1String("LDREF")).toString();
        } else if (rows.at(i).targetTable() == arp::import::AllowedTable::VarAssocTable61850) {
            vars << rows.at(i).value(QLatin1String("MMSVARNAME")).toString();
            notes << document.note(i);
        }
    }
    expect(lds == QStringList(QLatin1String("RULPROT"))
               && vars == QStringList() << QLatin1String("RULPROT/GGIO1.Ind1")
                                        << QLatin1String("RULPROT/GGIO1.Ind2"),
           "GOOSE 接入点下的逻辑设备和变量不导");
    expect(notes == QStringList() << QString::fromUtf8("开入&告警") << QString::fromUtf8("合位"),
           "dU 里有实体时文字接全；desc 只是对象名或占位词时取 dU，不取别的 DAI 的值");

    expect(file.open(QIODevice::WriteOnly | QIODevice::Truncate) && file.write(kTwoIeds) > 0,
           "写两个 IED 的文件");
    file.close();
    expect(!arp::import::SclParser::parseFile(path, &document, &error)
               && error.contains(QString::fromUtf8("多个 IED")) && document.rows().isEmpty(),
           "多个 IED 的文件不导，说明原因");
    QFile::remove(path);
}

/* 在内置示例（各列齐全、校验本来通过）的基础上改出重复的地址：示例里两个遥测同属装置 1，
 * 两个遥信也同属装置 1。 */
void checkAddresses()
{
    arp::import::ImportDocument sample;
    QString error;
    expectStep(arp::import::CsvParser::parseFile(QStringLiteral(":/import/samples/demo_points.csv"),
                                                &sample, &error),
               "读内置示例", error);
    QList<arp::import::ImportRow> rows = sample.rows();
    int analog = -1;
    int digital = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).targetTable() == arp::import::AllowedTable::RtAnalog) {
            if (analog < 0) {
                analog = i;
            } else {
                // 第二个遥测与第一个同一信息体地址、同一寄存器。
                rows[i].setValue(QLatin1String("POINTID"), rows.at(analog).value(QLatin1String("POINTID")));
                rows[i].setValue(QLatin1String("SEQINNODE"), 7);
                rows[analog].setValue(QLatin1String("SEQINNODE"), 7);
            }
        } else if (rows.at(i).targetTable() == arp::import::AllowedTable::RtDigital) {
            // 两个遥信用同一 FUN/INF，信息体地址错开。
            rows[i].setValue(QLatin1String("FUN"), 160);
            rows[i].setValue(QLatin1String("INF"), 64);
            rows[i].setValue(QLatin1String("POINTID"), 100 + i);
            digital = i;
        }
    }
    arp::import::ImportDocument changed;
    for (int i = 0; i < rows.size(); ++i) {
        changed.appendRow(rows.at(i));
    }
    QString errors = validateWithDefaults(changed).errors.join(QLatin1Char('\n'));
    expect(errors.contains(QLatin1String("POINTID 1")), "同一装置里重复的信息体地址报出来");
    expect(errors.contains(QLatin1String("SEQINNODE 7")), "同一装置里重复的寄存器报出来");
    expect(errors.contains(QLatin1String("0/160/64")), "同一装置里重复的 FUN/INF 报出来");
    if (!errors.contains(QLatin1String("POINTID 1"))) {
        std::fprintf(stderr, "%s\n", errors.toUtf8().constData());
    }

    // 换到另一台装置、换个 CPU 地址，就不算重复。
    rows[digital].setValue(QLatin1String("CPUADR"), 2);
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).targetTable() == arp::import::AllowedTable::RtAnalog && i != analog) {
            rows[i].setValue(QLatin1String("UNITID"), 2);
        }
    }
    arp::import::ImportDocument fixed;
    for (int i = 0; i < rows.size(); ++i) {
        fixed.appendRow(rows.at(i));
    }
    const arp::import::MappingValidationResult clean = validateWithDefaults(fixed);
    expect(clean.ok, "不同装置、不同 CPU 地址的同一地址不算重复");
    if (!clean.ok) {
        std::fprintf(stderr, "%s\n", clean.errors.join(QLatin1Char('\n')).toUtf8().constData());
    }
}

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
    checkIcd(db, &session, base + QLatin1String(".icd"));
    checkIcdRules(base + QLatin1String("-rules.icd"));
    checkAddresses();

    session.disconnectDb();
    expect(session.backend()->kind() == arp::import::ImportDbBackendKind::Memory, "断开后回到内存假库");
    db.close();
    QFile::remove(dbPath);
    QFile::remove(iniPath);
    QFile::remove(base + QLatin1String(".icd"));

    if (g_failed == 0) {
        std::printf("IMPORT_DB_CHECK_OK\n");
        return 0;
    }
    std::fprintf(stderr, "导入写库自检失败 %d 项\n", g_failed);
    return 1;
}
