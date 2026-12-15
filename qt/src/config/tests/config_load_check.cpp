/*
 * arp_config_load_check：配置装载库的端到端自检。
 *
 * 用法：arp_config_load_check <arp_db_sqlite 驱动路径> <01_schema.sql> <synthetic_fixture.sql>
 *       arp_config_load_check --help | --version
 *
 * 流程：在临时目录建 SQLite 库（ini 不写 password_env，覆盖「不写口令也能打开」），
 * 执行建库脚本和合成夹具，经 ConfigLoader 装载后核对行数、关键字段、NULL 与空串、
 * 按主键查找和按上级取子集。再把一个厂站的类型改成文本、把一个遥测的实数改成文本，
 * 装载必须失败，错误信息里要有表名、主键和列名。
 * 夹具是虚构数据，名字都是测试名。返回 0 表示通过。
 */

#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/config/config_values.h"

#include "arp/db/database.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QList>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QtGlobal>

#include <cstdio>

namespace arp {
namespace config {

namespace {

/* 建库脚本 146 条（142 张表、2 个视图、2 个 HTCOSLOG 二级索引），合成夹具 16 条。 */
const int kSchemaStatements = 146;
const int kFixtureStatements = 16;

const char kProgramName[] = "arp_config_load_check";
const char kVersionText[] = "arp_config_load_check 1.0";

/* 错误写到 stderr，格式为「程序名: 内容」。 */
int fail(const QString &message) {
    std::fprintf(stderr, "%s: %s\n", kProgramName, message.toUtf8().constData());
    return 1;
}

void printUsage() {
    std::printf("用法: arp_config_load_check <驱动路径> <01_schema.sql> <synthetic_fixture.sql>\n"
                "      arp_config_load_check --help | --version\n"
                "在临时目录建 SQLite 库，装载配置快照，核对行数、字段、NULL、层级查找，"
                "再核对类型错误的报告。\n");
}

/* 不写 password_env：SQLite 不用口令。 */
bool writeIni(const QString &path, const QString &driverPath, const QString &dbPath,
              QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QString::fromUtf8("无法写入临时配置: %1").arg(path);
        return false;
    }
    QString body;
    body += QLatin1String("driver=sqlite\n");
    body += QLatin1String("library=") + driverPath + QLatin1Char('\n');
    body += QLatin1String("host=\n");
    body += QLatin1String("port=0\n");
    body += QLatin1String("database=") + dbPath + QLatin1Char('\n');
    body += QLatin1String("user=\n");
    file.write(body.toUtf8());
    file.close();
    return true;
}

bool openDatabase(arp::db::Database &db, const QString &driverPath, const QString &dbPath,
                  const QString &iniPath, QString *error) {
    if (!writeIni(iniPath, driverPath, dbPath, error)) {
        return false;
    }
    return db.loadFromIni(iniPath, error) && db.open(error);
}

bool buildDatabase(arp::db::Database &db, const QString &schemaPath, const QString &fixturePath,
                   QString *error) {
    int statements = 0;
    if (!db.execScript(schemaPath, &statements, error)) {
        *error = QString::fromUtf8("建库脚本: %1").arg(*error);
        return false;
    }
    if (statements != kSchemaStatements) {
        *error = QString::fromUtf8("建库脚本语句数 %1，期望 %2").arg(statements).arg(kSchemaStatements);
        return false;
    }
    if (!db.execScript(fixturePath, &statements, error)) {
        *error = QString::fromUtf8("合成夹具: %1").arg(*error);
        return false;
    }
    if (statements != kFixtureStatements) {
        *error = QString::fromUtf8("合成夹具语句数 %1，期望 %2").arg(statements).arg(kFixtureStatements);
        return false;
    }
    return true;
}

bool expectInt(qint64 got, qint64 want, const char *label, QString *error) {
    if (got == want) {
        return true;
    }
    *error = QString::fromUtf8("%1: 期望 %2，实际 %3")
                 .arg(QString::fromUtf8(label)).arg(want).arg(got);
    return false;
}

bool expectReal(double got, double want, const char *label, QString *error) {
    if (got == want) {
        return true;
    }
    *error = QString::fromUtf8("%1: 期望 %2，实际 %3")
                 .arg(QString::fromUtf8(label)).arg(want).arg(got);
    return false;
}

bool expectText(const QString &got, const QString &want, const char *label, QString *error) {
    if (got == want) {
        return true;
    }
    *error = QString::fromUtf8("%1: 期望 '%2'，实际 '%3'")
                 .arg(QString::fromUtf8(label), want, got);
    return false;
}

bool expectTrue(bool ok, const char *label, QString *error) {
    if (ok) {
        return true;
    }
    *error = QString::fromUtf8("%1: 条件不成立").arg(QString::fromUtf8(label));
    return false;
}

/* 每张表的行数。 */
bool checkCounts(const ConfigSnapshot &s, QString *error) {
    return expectInt(s.sites.size(), 1, "CFGSITE 行数", error)
        && expectInt(s.bays.size(), 2, "CFGBAY 行数", error)
        && expectInt(s.equips.size(), 3, "CFGEQUIP 行数", error)
        && expectInt(s.units.size(), 1, "RTUNITINFO 行数", error)
        && expectInt(s.analogs.size(), 3, "RTANALOG 行数", error)
        && expectInt(s.digitals.size(), 2, "RTDIGITAL 行数", error)
        && expectInt(s.controls.size(), 1, "RTCONTROL 行数", error)
        && expectInt(s.powers.size(), 1, "RTPOWER 行数", error)
        && expectInt(s.ports.size(), 1, "CFGCOMMPORT 行数", error)
        && expectInt(s.sections.size(), 1, "CFGSECTION 行数", error);
}

/* 关键字段的值，按主键升序。 */
bool checkValues(const ConfigSnapshot &s, QString *error) {
    return expectText(s.sites.at(0).row.SITENAME, QStringLiteral("测试站"), "厂站名", error)
        && expectInt(s.sites.at(0).row.SITETYPE, 1, "厂站类型", error)
        && expectText(s.bays.at(0).row.BAYNAME, QStringLiteral("测试间隔1"), "间隔1 名", error)
        && expectText(s.bays.at(1).row.BAYNAME, QStringLiteral("测试间隔2"), "间隔2 名", error)
        && expectInt(s.bays.at(0).row.BAYWFLOCKYXID, -1, "间隔1 五防遥信标识（库缺省）", error)
        && expectText(s.equips.at(0).row.EQUIPNAME, QStringLiteral("测试设备1"), "设备1 名", error)
        && expectInt(s.equips.at(2).row.BAYID, 2, "设备3 所属间隔", error)
        && expectText(s.units.at(0).row.UNITNAME, QStringLiteral("测试装置1"), "装置名", error)
        && expectText(s.analogs.at(0).row.YCSIGNALNAME, QStringLiteral("测试遥测1"), "遥测1 名", error)
        && expectReal(s.analogs.at(0).row.REALVALUE, 12.5, "遥测1 实数值", error)
        && expectText(s.digitals.at(0).row.YXSIGNALNAME, QStringLiteral("测试遥信1"), "遥信1 名", error)
        && expectText(s.controls.at(0).row.CTRLSIGNALNAME, QStringLiteral("测试遥控1"), "遥控1 名", error)
        && expectText(s.powers.at(0).row.YMSIGNALNAME, QStringLiteral("测试遥脉1"), "遥脉1 名", error)
        && expectText(s.sections.at(0).row.SECTNAME, QStringLiteral("测试分段1"), "分段1 名", error)
        && expectText(s.ports.at(0).row.PORTNAME, QStringLiteral("测试端口1"), "端口1 名", error)
        && expectInt(s.ports.at(0).row.PORTINSECTID, 1, "端口1 所属分段", error);
}

/*
 * NULL 与空串、0 要分得开：
 * 间隔1 的 PT 和 CT 是 NULL，BREAKEROPENALARMMSG 是空串；
 * 间隔2 的 PT 是 10，BREAKEROPENALARMMSG 是 NULL；
 * 遥测2 的 REALVALUE 是 NULL；端口1 的 SITEID 没写，是 NULL。
 */
bool checkNullAndEmpty(const ConfigSnapshot &s, QString *error) {
    const ConfigRow<arp::CFGBAY> &bay1 = s.bays.at(0);
    const ConfigRow<arp::CFGBAY> &bay2 = s.bays.at(1);
    return expectTrue(bay1.isNull(QStringLiteral("PT")), "间隔1 PT 应为 NULL", error)
        && expectReal(bay1.row.PT, 0.0, "间隔1 PT 默认值", error)
        && expectTrue(bay1.isNull(QStringLiteral("CT")), "间隔1 CT 应为 NULL", error)
        && expectTrue(!bay1.isNull(QStringLiteral("BREAKEROPENALARMMSG")),
                      "间隔1 分闸告警是空串，不应为 NULL", error)
        && expectText(bay1.row.BREAKEROPENALARMMSG, QString(), "间隔1 分闸告警空串", error)
        && expectReal(bay2.row.PT, 10.0, "间隔2 PT", error)
        && expectTrue(!bay2.isNull(QStringLiteral("PT")), "间隔2 PT 不应为 NULL", error)
        && expectTrue(bay2.isNull(QStringLiteral("BREAKEROPENALARMMSG")),
                      "间隔2 分闸告警应为 NULL", error)
        && expectTrue(s.analogs.at(1).isNull(QStringLiteral("REALVALUE")),
                      "遥测2 REALVALUE 应为 NULL", error)
        && expectTrue(s.ports.at(0).isNull(QStringLiteral("SITEID")),
                      "端口1 SITEID 应为 NULL", error);
}

/* 按主键查找，以及按上级取子集。 */
bool checkLookups(const ConfigSnapshot &s, QString *error) {
    const ConfigRow<arp::CFGBAY> *bay2 = findBay(s, 2);
    const ConfigRow<arp::RTANALOG> *analog2 = findAnalog(s, 2);
    return expectTrue(findSite(s, 1) != nullptr, "厂站 1 应能找到", error)
        && expectTrue(findSite(s, 99) == nullptr, "厂站 99 不应存在", error)
        && expectTrue(bay2 != nullptr, "间隔 2 应能找到", error)
        && expectText(bay2->row.BAYNAME, QStringLiteral("测试间隔2"), "间隔 2 名", error)
        && expectTrue(analog2 != nullptr && analog2->row.POINTID == 2,
                      "遥测 2 的点号应为 2", error)
        && expectTrue(findPort(s, 1) != nullptr && findSection(s, 1) != nullptr
                          && findPower(s, 1) != nullptr && findControl(s, 1) != nullptr
                          && findDigital(s, 2) != nullptr && findUnit(s, 1) != nullptr
                          && findEquip(s, 3) != nullptr,
                      "各表主键应能找到", error)
        && expectInt(baysOfSite(s, 1).size(), 2, "厂站 1 下的间隔数", error)
        && expectInt(equipsOfBay(s, 1).size(), 2, "间隔 1 下的设备数", error)
        && expectInt(equipsOfBay(s, 2).size(), 1, "间隔 2 下的设备数", error)
        && expectInt(equipsOfBay(s, 1).at(1)->row.EQUIPID, 2, "间隔 1 下第二台设备", error)
        && expectInt(unitsOfSite(s, 1).size(), 1, "厂站 1 下的装置数", error)
        && expectInt(analogsOfUnit(s, 1).size(), 3, "装置 1 下的遥测数", error)
        && expectInt(digitalsOfUnit(s, 1).size(), 2, "装置 1 下的遥信数", error)
        && expectInt(controlsOfUnit(s, 1).size(), 1, "装置 1 下的遥控数", error)
        && expectInt(powersOfUnit(s, 1).size(), 1, "装置 1 下的遥脉数", error)
        && expectInt(analogsOfUnit(s, 99).size(), 0, "不存在的装置下遥测数", error);
}

/* 装载失败，错误信息里要有每一个指定的片段。 */
bool expectLoadFails(arp::db::Database &db, const char *label, const QStringList &mustContain,
                     QString *error) {
    ConfigLoader loader;
    ConfigSnapshot snapshot;
    QString loadError;
    if (loader.load(db, &snapshot, &loadError)) {
        *error = QString::fromUtf8("%1: 应当装载失败").arg(QString::fromUtf8(label));
        return false;
    }
    for (int i = 0; i < mustContain.size(); ++i) {
        if (!loadError.contains(mustContain.at(i))) {
            *error = QString::fromUtf8("%1: 错误信息缺少 %2，实际为 %3")
                         .arg(QString::fromUtf8(label), mustContain.at(i), loadError);
            return false;
        }
    }
    return true;
}

/* 系统运行参数：单行，遥控超时由 operateTimeoutSeconds 唯一给出。 */
bool checkSysInfo(const ConfigSnapshot &s, QString *error) {
    qint64 seconds = 0;
    return expectInt(s.sysInfo.size(), 1, "SYSINFOTABLE 行数", error)
        && expectTrue(sysInfoOf(s) != nullptr, "sysInfoOf 应能取到系统参数", error)
        && expectInt(s.sysInfo.at(0).row.OPERTIMEOUT, 30, "遥控超时 OPERTIMEOUT", error)
        && expectTrue(operateTimeoutSeconds(s, &seconds) && seconds == 30,
                      "operateTimeoutSeconds 应给出 30", error)
        && expectInt(s.sysInfo.at(0).row.ANETYXID, 1, "ANETYXID", error)
        && expectInt(s.sysInfo.at(0).row.BNETYXID, 2, "BNETYXID", error);
}

/* 写入装置 1 的二进制列，参数绑定，然后装载回来核对。 */
bool setUnitBlob(arp::db::Database &db, const DbParam &value, QString *error) {
    QList<DbParam> params;
    params << value << DbParam::integerParam(1);
    return db.execParams(QStringLiteral("UPDATE \"RTUNITINFO\" SET \"YCYXCHANNELLINKEDINFO\" = ? "
                                        "WHERE \"UNITID\" = ?"),
                         params, error);
}

bool loadUnitBlob(arp::db::Database &db, bool *isNull, QByteArray *bytes, QString *error) {
    ConfigLoader loader;
    QList<ConfigRow<arp::RTUNITINFO>> units;
    if (!loader.loadUnits(db, &units, error) || units.size() != 1) {
        *error = QStringLiteral("装载装置失败: %1").arg(*error);
        return false;
    }
    *isNull = units.at(0).isNull(QStringLiteral("YCYXCHANNELLINKEDINFO"));
    *bytes = units.at(0).row.YCYXCHANNELLINKEDINFO;
    return true;
}

/*
 * 二进制列：含 0 字节的数据、空二进制、NULL 三者分开，经参数绑定写入，经版本 2 读回。
 * 版本 2 及以上的驱动是必需的，所以这里先核对 apiVersion。
 */
bool checkBinaryColumn(arp::db::Database &db, QString *error) {
    if (!expectTrue(db.apiVersion() >= 2, "驱动 ABI 版本至少为 2", error)) {
        return false;
    }
    const QByteArray payload = QByteArray::fromHex("00ff00017f00");
    bool isNull = true;
    QByteArray bytes;
    if (!setUnitBlob(db, DbParam::bytes(payload), error) || !loadUnitBlob(db, &isNull, &bytes, error)
        || !expectTrue(!isNull && bytes == payload, "含 0 字节的二进制应原样读回", error)) {
        return false;
    }
    if (!setUnitBlob(db, DbParam::bytes(QByteArray()), error)
        || !loadUnitBlob(db, &isNull, &bytes, error)
        || !expectTrue(!isNull && bytes.isEmpty(), "空二进制不是 NULL", error)) {
        return false;
    }
    if (!setUnitBlob(db, DbParam::nullParam(), error) || !loadUnitBlob(db, &isNull, &bytes, error)
        || !expectTrue(isNull, "NULL 应被标记为 NULL", error)) {
        return false;
    }
    return true;
}

/* 注入类型错误：整数列写文本、实数列写文本，装载都要失败并报出位置；恢复后装载成功。 */
bool checkTypeErrors(arp::db::Database &db, QString *error) {
    QString sqlError;
    const QString badSite = QStringLiteral("UPDATE \"CFGSITE\" SET \"SITETYPE\" = 'abc' "
                                           "WHERE \"SITEID\" = 1");
    if (!db.exec(badSite, &sqlError)) {
        *error = QString::fromUtf8("注入整数错误失败: %1").arg(sqlError);
        return false;
    }
    if (!expectLoadFails(db, "整数列类型错误",
                         QStringList() << QStringLiteral("CFGSITE") << QStringLiteral("SITEID=1")
                                       << QStringLiteral("SITETYPE"),
                         error)) {
        return false;
    }
    if (!db.exec(QStringLiteral("UPDATE \"CFGSITE\" SET \"SITETYPE\" = 1 WHERE \"SITEID\" = 1"),
                 &sqlError)
        || !db.exec(QStringLiteral("UPDATE \"RTANALOG\" SET \"REALVALUE\" = 'xyz' "
                                   "WHERE \"YCSIGNALID\" = 1"),
                    &sqlError)) {
        *error = QString::fromUtf8("注入实数错误失败: %1").arg(sqlError);
        return false;
    }
    if (!expectLoadFails(db, "实数列类型错误",
                         QStringList() << QStringLiteral("RTANALOG") << QStringLiteral("YCSIGNALID=1")
                                       << QStringLiteral("REALVALUE"),
                         error)) {
        return false;
    }
    if (!db.exec(QStringLiteral("UPDATE \"RTANALOG\" SET \"REALVALUE\" = NULL "
                                "WHERE \"YCSIGNALID\" = 1"),
                 &sqlError)) {
        *error = QString::fromUtf8("恢复遥测 1 失败: %1").arg(sqlError);
        return false;
    }
    ConfigLoader loader;
    ConfigSnapshot restored;
    if (!loader.load(db, &restored, error)) {
        *error = QString::fromUtf8("恢复后装载应当成功: %1").arg(*error);
        return false;
    }
    return true;
}

/* 运行决策用的表各写一行合成数据。画面内容含 0 字节，按字节绑定写入。 */
bool insertRuntimeRows(arp::db::Database &db, QString *error) {
    QList<DbParam> picture;
    picture << DbParam::integerParam(1) << DbParam::text(QStringLiteral("合成画面1.svg"))
            << DbParam::text(QStringLiteral("v1")) << DbParam::text(QStringLiteral("2026-11-09 09:30:00"))
            << DbParam::bytes(QByteArray::fromHex("0000ff0102")) << DbParam::integerParam(1)
            << DbParam::integerParam(0) << DbParam::bytes(QString::fromUtf8("合成画面").toUtf8());
    if (!db.execParams(QStringLiteral("INSERT INTO \"PICFILEINFO\" (\"PICID\", \"PICFILENAME\", "
                                      "\"PICVERSIONINFO\", \"LASTSAVETIME\", \"PICCONTENT\", \"SITEID\", "
                                      "\"PICTYPE\", \"QTCONTENT\") VALUES (?, ?, ?, ?, ?, ?, ?, ?)"),
                       picture, error)) {
        return false;
    }
    QList<DbParam> group;
    group << DbParam::integerParam(1) << DbParam::text(QStringLiteral("合成符号组"))
          << DbParam::text(QStringLiteral("合成备注"));
    if (!db.execParams(QStringLiteral("INSERT INTO \"SYMBOLGRPINFO\" (\"GRPID\", \"GRPNAME\", \"REMARK\") "
                                      "VALUES (?, ?, ?)"), group, error)) {
        return false;
    }
    QList<DbParam> graphic;
    graphic << DbParam::integerParam(1) << DbParam::text(QStringLiteral("合成图元"))
            << DbParam::text(QStringLiteral("合成图元备注")) << DbParam::integerParam(0)
            << DbParam::integerParam(1) << DbParam::integerParam(1);
    if (!db.execParams(QStringLiteral("INSERT INTO \"SYMBOLFILEINFO\" (\"GRAID\", \"GRANAME\", \"REMARK\", "
                                      "\"FILEID\", \"GRATYPE\", \"GRPID\") VALUES (?, ?, ?, ?, ?, ?)"),
                       graphic, error)) {
        return false;
    }
    QList<DbParam> policy;
    policy << DbParam::integerParam(1) << DbParam::integerParam(1) << DbParam::integerParam(7)
           << DbParam::text(QStringLiteral("P-07"));
    if (!db.execParams(QStringLiteral("INSERT INTO \"SYMBOLGRPPOLICYINFO\" (\"ID\", \"GRPID\", \"POLID\", "
                                      "\"REMARK\") VALUES (?, ?, ?, ?)"), policy, error)) {
        return false;
    }
    QList<DbParam> sign;
    sign << DbParam::integerParam(1) << DbParam::integerParam(0) << DbParam::integerParam(0)
         << DbParam::text(QStringLiteral("合成挂牌图")) << DbParam::integerParam(1)
         << DbParam::integerParam(10) << DbParam::integerParam(20) << DbParam::integerParam(0)
         << DbParam::integerParam(0) << DbParam::text(QStringLiteral("合成挂牌"))
         << DbParam::integerParam(1) << DbParam::integerParam(0);
    return db.execParams(QStringLiteral("INSERT INTO \"SIGNDATA\" (\"LOCALID\", \"REMOTEID\", \"SIGNINDEX\", "
                                        "\"PICNAME\", \"SIGNTYPE\", \"POINTX\", \"POINTY\", \"TEXTCOLOR\", "
                                        "\"BACKCOLOR\", \"TEXTNAME\", \"SHOWTEXT\", \"NOACTIVE\") "
                                        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"), sign, error);
}

/* 新增五张表：每张一行，核对行数、关键字段、策略编码和画面的二进制内容。 */
bool checkRuntimeTables(const ConfigSnapshot &s, QString *error) {
    return expectInt(s.pictures.size(), 1, "PICFILEINFO 行数", error)
        && expectInt(s.symbolFiles.size(), 1, "SYMBOLFILEINFO 行数", error)
        && expectInt(s.symbolGroups.size(), 1, "SYMBOLGRPINFO 行数", error)
        && expectInt(s.symbolPolicies.size(), 1, "SYMBOLGRPPOLICYINFO 行数", error)
        && expectInt(s.signs.size(), 1, "SIGNDATA 行数", error)
        && expectTrue(s.pictures.at(0).row.PICCONTENT == QByteArray::fromHex("0000ff0102"),
                      "画面内容含 0 字节应原样装载", error)
        && expectTrue(s.pictures.at(0).row.QTCONTENT == QString::fromUtf8("合成画面").toUtf8(),
                      "画面 QT 内容应原样装载", error)
        && expectText(s.pictures.at(0).row.LASTSAVETIME.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
                      QStringLiteral("2026-11-09 09:30:00"), "画面保存时间", error)
        && expectText(s.pictures.at(0).row.PICFILENAME, QStringLiteral("合成画面1.svg"), "画面文件名", error)
        && expectText(s.symbolFiles.at(0).row.GRANAME, QStringLiteral("合成图元"), "图元名", error)
        && expectInt(s.symbolFiles.at(0).row.GRPID, 1, "图元所属符号组", error)
        && expectText(s.symbolGroups.at(0).row.GRPNAME, QStringLiteral("合成符号组"), "符号组名", error)
        && expectText(s.symbolPolicies.at(0).row.REMARK, QStringLiteral("P-07"), "策略编码", error)
        && expectInt(s.symbolPolicies.at(0).row.POLID, 7, "策略标识", error)
        && expectText(s.signs.at(0).row.PICNAME, QStringLiteral("合成挂牌图"), "挂牌图名", error)
        && expectInt(s.signs.at(0).row.POINTX, 10, "挂牌 X", error)
        && expectInt(s.signs.at(0).row.POINTY, 20, "挂牌 Y", error)
        && expectInt(s.signs.at(0).row.NOACTIVE, 0, "挂牌未激活标志", error);
}

/*
 * 遥信的分合闸点、遥测的限值和死区、闪烁标志：先经参数绑定写一组数，再装载回来核对。
 * 这一段放在最后跑，前面的核对不受影响。
 */
bool checkDecisionColumns(arp::db::Database &db, QString *error) {
    QList<DbParam> digital;
    digital << DbParam::integerParam(2) << DbParam::integerParam(101) << DbParam::integerParam(102)
            << DbParam::integerParam(1);
    if (!db.execParams(QStringLiteral("UPDATE \"RTDIGITAL\" SET \"POINTTYPE\" = ?, \"CLOSEPOINTID\" = ?, "
                                      "\"OPENPOINTID\" = ? WHERE \"YXSIGNALID\" = ?"), digital, error)) {
        return false;
    }
    QList<DbParam> analog;
    analog << DbParam::realParam(80.5) << DbParam::realParam(1.5) << DbParam::realParam(10.0)
           << DbParam::realParam(0.5) << DbParam::realParam(95.0) << DbParam::realParam(0.25)
           << DbParam::realParam(2.0) << DbParam::realParam(0.75) << DbParam::integerParam(1)
           << DbParam::integerParam(1);
    if (!db.execParams(QStringLiteral("UPDATE \"RTANALOG\" SET \"ALARMTOP\" = ?, \"ALARMTOPDEATH\" = ?, "
                                      "\"ALARMBOTTOM\" = ?, \"ALARMBOTTOMDEATH\" = ?, \"ALARMHITOP\" = ?, "
                                      "\"ALARMHITOPDEATH\" = ?, \"ALARMLOWBOTTOM\" = ?, "
                                      "\"ALARMLOWBOTTOMDEATH\" = ?, \"ALARMFLASHFLAG\" = ? "
                                      "WHERE \"YCSIGNALID\" = ?"), analog, error)) {
        return false;
    }
    ConfigLoader loader;
    ConfigSnapshot s;
    if (!loader.load(db, &s, error)) {
        return false;
    }
    const ConfigRow<arp::RTDIGITAL> *yx = findDigital(s, 1);
    const ConfigRow<arp::RTANALOG> *yc = findAnalog(s, 1);
    if (yx == nullptr || yc == nullptr) {
        *error = QStringLiteral("装载后找不到遥信 1 或遥测 1");
        return false;
    }
    return expectInt(yx->row.POINTTYPE, 2, "遥信 POINTTYPE", error)
        && expectInt(yx->row.CLOSEPOINTID, 101, "遥信 CLOSEPOINTID", error)
        && expectInt(yx->row.OPENPOINTID, 102, "遥信 OPENPOINTID", error)
        && expectReal(yc->row.ALARMTOP, 80.5, "遥测 ALARMTOP", error)
        && expectReal(yc->row.ALARMTOPDEATH, 1.5, "遥测 ALARMTOPDEATH", error)
        && expectReal(yc->row.ALARMBOTTOM, 10.0, "遥测 ALARMBOTTOM", error)
        && expectReal(yc->row.ALARMBOTTOMDEATH, 0.5, "遥测 ALARMBOTTOMDEATH", error)
        && expectReal(yc->row.ALARMHITOP, 95.0, "遥测 ALARMHITOP", error)
        && expectReal(yc->row.ALARMHITOPDEATH, 0.25, "遥测 ALARMHITOPDEATH", error)
        && expectReal(yc->row.ALARMLOWBOTTOM, 2.0, "遥测 ALARMLOWBOTTOM", error)
        && expectReal(yc->row.ALARMLOWBOTTOMDEATH, 0.75, "遥测 ALARMLOWBOTTOMDEATH", error)
        && expectInt(yc->row.ALARMFLASHFLAG, 1, "遥测 ALARMFLASHFLAG", error);
}

/*
 * 脚本切分：引号里的分号要原样保留，'' 是转义的引号，多行字符串里的分号也一样。
 * 写一个临时脚本，经 execScript 执行，再从 SYMBOLGRPPOLICYINFO 装载回来核对 REMARK。
 */
bool checkSemicolonScript(arp::db::Database &db, const QString &scriptPath, QString *error) {
    QFile file(scriptPath);
    if (!file.open(QIODevice::WriteOnly)) {
        *error = QStringLiteral("无法写入临时脚本");
        return false;
    }
    file.write(QString::fromUtf8(
                   "-- 合成脚本：引号里的分号和转义的引号要原样保留。\n"
                   "INSERT INTO \"SYMBOLGRPPOLICYINFO\" (\"ID\", \"GRPID\", \"POLID\", \"REMARK\") "
                   "VALUES (2, 1, 8, 'P;08 ''x''');\n"
                   "INSERT INTO \"SYMBOLGRPPOLICYINFO\" (\"ID\", \"GRPID\", \"POLID\", \"REMARK\") "
                   "VALUES (3, 1, 9, 'line one;\n"
                   "line two');\n").toUtf8());
    file.close();
    int statements = 0;
    if (!db.execScript(scriptPath, &statements, error)) {
        return false;
    }
    if (!expectInt(statements, 2, "脚本语句数", error)) {
        return false;
    }
    ConfigLoader loader;
    QList<ConfigRow<arp::SYMBOLGRPPOLICYINFO>> rows;
    if (!loader.loadSymbolPolicies(db, &rows, error)) {
        return false;
    }
    return expectInt(rows.size(), 3, "策略行数", error)
        && expectText(rows.at(1).row.REMARK, QString::fromUtf8("P;08 'x'"), "引号里的分号", error)
        && expectText(rows.at(2).row.REMARK, QString::fromUtf8("line one;\nline two"), "多行字符串里的分号", error);
}

/* 调度转发表：两行调度通道、三行转发信号，合成数据。 */
bool insertDispatchRows(arp::db::Database &db, QString *error) {
    const QString dispatchSql = QStringLiteral(
        "INSERT INTO \"CFGDIAODU\" (\"DIAODUID\", \"SITEID\", \"NODEALIAID\", \"DDNO\", \"SECTALIAID\", "
        "\"MASTERPORTINSECTID\", \"SLAVEPORTINSECTID\", \"MASTERSTATIONID\", \"SLAVESTATIONID\", \"NUMYC_A\", "
        "\"NUMYC_B\", \"NUMYC_C\", \"NUMYX_SP\", \"NUMYX_DP\", \"NUMYX_EV\", \"ISUSED\", \"PROTOCOLID\", "
        "\"IFFROMHT\", \"RES\") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    QList<DbParam> first;
    first << DbParam::integerParam(1) << DbParam::integerParam(1) << DbParam::integerParam(1)
          << DbParam::integerParam(7) << DbParam::integerParam(2) << DbParam::integerParam(3)
          << DbParam::integerParam(4) << DbParam::integerParam(5) << DbParam::integerParam(6)
          << DbParam::integerParam(8) << DbParam::integerParam(9) << DbParam::integerParam(10)
          << DbParam::integerParam(11) << DbParam::integerParam(12) << DbParam::integerParam(13)
          << DbParam::integerParam(1) << DbParam::integerParam(104) << DbParam::integerParam(0)
          << DbParam::text(QStringLiteral("合成保留"));
    if (!db.execParams(dispatchSql, first, error)) {
        return false;
    }
    QList<DbParam> second;
    second << DbParam::integerParam(2) << DbParam::integerParam(1) << DbParam::integerParam(1)
           << DbParam::integerParam(8) << DbParam::integerParam(2) << DbParam::integerParam(3)
           << DbParam::integerParam(4) << DbParam::integerParam(5) << DbParam::integerParam(6)
           << DbParam::integerParam(8) << DbParam::integerParam(9) << DbParam::integerParam(10)
           << DbParam::integerParam(11) << DbParam::integerParam(12) << DbParam::integerParam(13)
           << DbParam::integerParam(0) << DbParam::integerParam(104) << DbParam::integerParam(0)
           << DbParam::nullParam();
    if (!db.execParams(dispatchSql, second, error)) {
        return false;
    }
    const QString signalSql = QStringLiteral(
        "INSERT INTO \"CFGDIAODUSIG\" (\"ID\", \"SITEID\", \"NODEALIAID\", \"DDSEQID\", \"HTSEQID\", "
        "\"SIGTYPE\", \"DDNO\", \"UNITID\", \"CHANNELID\", \"CHANNELNAME\", \"UNITNAME\", \"VALIDFLAG\", "
        "\"SCALE\", \"MMSVARNAME\", \"DDFUN\", \"DDINF\", \"UNITLOGICID\", \"SIGSUBTYPE\", \"CPUADR\", "
        "\"YCPTORCT\", \"YCOFF\", \"YCRANGE\", \"YCSCOPE\", \"YXSOETRANSFER\", \"LOCKSVG\") "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    for (int id = 1; id <= 3; ++id) {
        QList<DbParam> sig;
        sig << DbParam::integerParam(id) << DbParam::integerParam(1) << DbParam::integerParam(1)
            << DbParam::integerParam(1000 + id) << DbParam::integerParam(2000 + id)
            << DbParam::integerParam(id == 2 ? 2 : 1) << DbParam::integerParam(7)
            << DbParam::integerParam(1) << DbParam::integerParam(id)
            << DbParam::text(QString::fromUtf8("合成通道%1").arg(id))
            << DbParam::text(QStringLiteral("合成装置1")) << DbParam::integerParam(1)
            << DbParam::realParam(id == 2 ? 0.5 : (id == 1 ? 1.5 : 2.0))
            << DbParam::text(QStringLiteral("合成变量")) << DbParam::integerParam(0)
            << DbParam::integerParam(0) << DbParam::integerParam(1) << DbParam::integerParam(0)
            << DbParam::integerParam(0) << DbParam::realParam(1.25) << DbParam::realParam(0.5)
            << DbParam::realParam(100.0) << DbParam::integerParam(1) << DbParam::integerParam(0)
            << DbParam::integerParam(0);
        if (!db.execParams(signalSql, sig, error)) {
            return false;
        }
    }
    /* 对上监控转发通道（CFGHOST）：两行，倒序插入核对按 ID 升序，第二行停用且 RESINFO 为 NULL。 */
    const QString hostSql = QStringLiteral(
        "INSERT INTO \"CFGHOST\" (\"ID\", \"SITEID\", \"NODEALIAID\", \"HOSTNO\", \"ISUSED\", "
        "\"PROTOCOLID\", \"MASTERSTATIONID\", \"SLAVESTATIONID\", \"DDNO\", \"MASTERPORTINSECTID\", "
        "\"SLAVEPORTINSECTID\", \"RES\", \"NETPORTPARAM\", \"FULLSCALE\", \"FILTERYXSTATE\", "
        "\"FILTERYX\", \"CHECKYKLOCK\", \"NEWRES\", \"SECTID\", \"RESINFO\", "
        "\"HOSTPORTDESCRIPTION\", \"HOSTUPTYPE\", \"HOSTUPSUBTYPE\", \"UNITFORWARDINFOFILEID\") "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    QList<DbParam> host2;
    host2 << DbParam::integerParam(2) << DbParam::integerParam(1) << DbParam::integerParam(1)
          << DbParam::integerParam(2) << DbParam::integerParam(0) << DbParam::integerParam(104)
          << DbParam::integerParam(1) << DbParam::integerParam(6) << DbParam::integerParam(7)
          << DbParam::integerParam(4) << DbParam::integerParam(0) << DbParam::nullParam()
          << DbParam::nullParam() << DbParam::integerParam(32767) << DbParam::integerParam(1)
          << DbParam::nullParam() << DbParam::integerParam(0) << DbParam::nullParam()
          << DbParam::integerParam(10) << DbParam::nullParam()
          << DbParam::text(QStringLiteral("合成停用主机")) << DbParam::integerParam(0)
          << DbParam::integerParam(0) << DbParam::integerParam(0);
    if (!db.execParams(hostSql, host2, error)) {
        return false;
    }
    QList<DbParam> host1;
    host1 << DbParam::integerParam(1) << DbParam::integerParam(1) << DbParam::integerParam(1)
          << DbParam::integerParam(1) << DbParam::integerParam(1) << DbParam::integerParam(104)
          << DbParam::integerParam(1) << DbParam::integerParam(5) << DbParam::integerParam(7)
          << DbParam::integerParam(3) << DbParam::integerParam(0) << DbParam::text(QStringLiteral("保留"))
          << DbParam::text(QStringLiteral("1,2404,192.0.2.10,192.0.2.1"))
          << DbParam::integerParam(2047) << DbParam::integerParam(1)
          << DbParam::text(QStringLiteral("2001")) << DbParam::integerParam(1)
          << DbParam::text(QStringLiteral("扩展")) << DbParam::integerParam(10)
          << DbParam::text(QStringLiteral("SBFLAG=0"))
          << DbParam::text(QStringLiteral("合成主机通道1")) << DbParam::integerParam(2)
          << DbParam::integerParam(0) << DbParam::integerParam(0);
    if (!db.execParams(hostSql, host1, error)) {
        return false;
    }
    /* 遥测调度范围：两行，ID 倒序插入，装载后按 ID 升序；第二行附加标记为 NULL。 */
    return db.exec(QStringLiteral("INSERT INTO \"YCDDSCOPEMODEL\" (\"ID\", \"YCPROPERTYNAME\", \"DDSCOPE\", "
                                  "\"TAGINFO\") VALUES (2, '合成电压', 250, '合成标记')"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"YCDDSCOPEMODEL\" (\"ID\", \"YCPROPERTYNAME\", \"DDSCOPE\") "
                                  "VALUES (1, '合成电流', 1200)"),
                   error);
}

/* 调度转发表装入后核对行数、主键顺序和关键列（含 NULL 与实数）。 */
bool checkDispatchTables(const ConfigSnapshot &s, QString *error) {
    return expectInt(s.hosts.size(), 2, "CFGHOST 行数", error)
        && expectInt(s.hosts.at(0).row.ID, 1, "主机转发按 ID 升序", error)
        && expectInt(s.hosts.at(0).row.DDNO, 7, "主机转发 1 关联转发表", error)
        && expectInt(s.hosts.at(0).row.SECTID, 10, "主机转发 1 板卡", error)
        && expectInt(s.hosts.at(0).row.MASTERPORTINSECTID, 3, "主机转发 1 主端口", error)
        && expectInt(s.hosts.at(0).row.FULLSCALE, 2047, "主机转发 1 满码值", error)
        && expectText(s.hosts.at(0).row.NETPORTPARAM,
                      QStringLiteral("1,2404,192.0.2.10,192.0.2.1"), "主机转发 1 网络参数", error)
        && expectText(s.hosts.at(0).row.RESINFO, QStringLiteral("SBFLAG=0"), "主机转发 1 保留信息",
                      error)
        && expectText(s.hosts.at(0).row.HOSTPORTDESCRIPTION, QStringLiteral("合成主机通道1"),
                      "主机转发 1 描述", error)
        && expectInt(s.hosts.at(1).row.ISUSED, 0, "主机转发 2 未启用", error)
        && expectTrue(s.hosts.at(1).isNull(QStringLiteral("RESINFO")), "主机转发 2 保留信息为 NULL",
                      error)
        && expectInt(s.dispatches.size(), 2, "CFGDIAODU 行数", error)
        && expectInt(s.dispatchSignals.size(), 3, "CFGDIAODUSIG 行数", error)
        && expectInt(s.dispatches.at(0).row.DIAODUID, 1, "调度通道 1 标识", error)
        && expectInt(s.dispatches.at(0).row.DDNO, 7, "调度通道 1 调度编号", error)
        && expectInt(s.dispatches.at(0).row.MASTERSTATIONID, 5, "调度通道 1 主站", error)
        && expectInt(s.dispatches.at(0).row.PROTOCOLID, 104, "调度通道 1 规约", error)
        && expectText(s.dispatches.at(0).row.RES, QStringLiteral("合成保留"), "调度通道 1 保留字段", error)
        && expectInt(s.dispatches.at(1).row.ISUSED, 0, "调度通道 2 未启用", error)
        && expectTrue(s.dispatches.at(1).isNull(QStringLiteral("RES")), "调度通道 2 保留字段为 NULL", error)
        && expectInt(s.dispatchSignals.at(0).row.DDSEQID, 1001, "转发信号 1 调度点序号", error)
        && expectText(s.dispatchSignals.at(1).row.CHANNELNAME, QStringLiteral("合成通道2"), "转发信号 2 通道名", error)
        && expectInt(s.dispatchSignals.at(1).row.SIGTYPE, 2, "转发信号 2 信号类型", error)
        && expectReal(s.dispatchSignals.at(0).row.SCALE, 1.5, "转发信号 1 标度", error)
        && expectReal(s.dispatchSignals.at(2).row.YCRANGE, 100.0, "转发信号 3 量程", error)
        && expectInt(s.dispatchScopeModels.size(), 2, "YCDDSCOPEMODEL 行数", error)
        && expectInt(s.dispatchScopeModels.at(0).row.ID, 1, "遥测调度范围按 ID 升序", error)
        && expectText(s.dispatchScopeModels.at(0).row.YCPROPERTYNAME, QStringLiteral("合成电流"),
                      "遥测调度范围 1 属性名", error)
        && expectInt(s.dispatchScopeModels.at(0).row.DDSCOPE, 1200, "遥测调度范围 1 满度", error)
        && expectTrue(s.dispatchScopeModels.at(0).isNull(QStringLiteral("TAGINFO")),
                      "遥测调度范围 1 附加标记为 NULL", error)
        && expectInt(s.dispatchScopeModels.at(1).row.DDSCOPE, 250, "遥测调度范围 2 满度", error);
}

/*
 * 遥设（ARPSET）：三行合成数据，故意按 3、1、2 的顺序写入，核对装载后按主键升序。
 * 第 1 行可空列都为 NULL，第 2 行 SHORTADDR61850 为空串，第 3 行挂在装置 2 下。
 */
bool insertSetpointRows(arp::db::Database &db, QString *error) {
    const QString sql = QStringLiteral(
        "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
        "\"UNITMODELID\", \"CPUADR\", \"MMSVARNAME\", \"SEQINNODE\", \"POINTID\", "
        "\"SHORTADDR61850\", \"NEEDCHECKVALUE\") "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)");
    const qint64 ids[] = {3, 1, 2};
    for (int i = 0; i < 3; ++i) {
        const qint64 id = ids[i];
        QList<DbParam> row;
        row << DbParam::integerParam(id) << DbParam::text(QString::fromUtf8("合成遥设%1").arg(id))
            << DbParam::integerParam(1) << DbParam::integerParam(id == 3 ? 2 : 1)
            << DbParam::integerParam(id) << DbParam::integerParam(1) << DbParam::integerParam(1)
            << DbParam::integerParam(0) << DbParam::integerParam(id == 3 ? 2 : 1)
            << DbParam::integerParam(1) << DbParam::integerParam(0);
        row << (id == 1 ? DbParam::nullParam() : DbParam::text(QStringLiteral("LD0/GGIO1.SPCSO1")));
        row << DbParam::integerParam(10 + id) << DbParam::integerParam(6000 + id);
        row << (id == 1 ? DbParam::nullParam() : DbParam::text(QString()));
        row << (id == 1 ? DbParam::nullParam() : DbParam::integerParam(1));
        if (!db.execParams(sql, row, error)) {
            return false;
        }
    }
    return true;
}

/* 遥设装入后核对行数、主键顺序、关键列、NULL 与空串、查找和按装置取子集。 */
bool checkSetpoints(const ConfigSnapshot &s, QString *error) {
    if (!expectInt(s.setpoints.size(), 3, "ARPSET 行数", error)) {
        return false;
    }
    const ConfigRow<arp::ARPSET> &first = s.setpoints.at(0);
    const ConfigRow<arp::ARPSET> &second = s.setpoints.at(1);
    const ConfigRow<arp::ARPSET> *third = findSetpoint(s, 3);
    return expectInt(first.row.YSSIGNALID, 1, "遥设按主键升序", error)
        && expectInt(s.setpoints.at(2).row.YSSIGNALID, 3, "遥设最后一行", error)
        && expectText(first.row.YSSIGNALNAME, QStringLiteral("合成遥设1"), "遥设 1 名", error)
        && expectInt(first.row.SEQINNODE, 11, "遥设 1 节点内序号", error)
        && expectInt(first.row.POINTID, 6001, "遥设 1 点号", error)
        && expectInt(first.row.CHANNELTYPE, 1, "遥设 1 通道类型", error)
        && expectTrue(first.isNull(QStringLiteral("MMSVARNAME"))
                          && first.isNull(QStringLiteral("SHORTADDR61850"))
                          && first.isNull(QStringLiteral("NEEDCHECKVALUE")),
                      "遥设 1 可空列为 NULL", error)
        && expectInt(first.row.NEEDCHECKVALUE, 0, "NULL 的核对标志保持默认 0", error)
        && expectTrue(!second.isNull(QStringLiteral("SHORTADDR61850"))
                          && second.row.SHORTADDR61850.isEmpty(),
                      "遥设 2 短地址是空串而不是 NULL", error)
        && expectText(second.row.MMSVARNAME, QStringLiteral("LD0/GGIO1.SPCSO1"), "遥设 2 变量名",
                      error)
        && expectInt(second.row.NEEDCHECKVALUE, 1, "遥设 2 核对标志", error)
        && expectTrue(third != nullptr && third->row.UNITID == 2 && third->row.BAYID == 2,
                      "遥设 3 应能找到，属装置 2", error)
        && expectTrue(findSetpoint(s, 99) == nullptr, "遥设 99 不应存在", error)
        && expectInt(setpointsOfUnit(s, 1).size(), 2, "装置 1 下的遥设数", error)
        && expectInt(setpointsOfUnit(s, 1).at(1)->row.YSSIGNALID, 2, "装置 1 下第二个遥设", error)
        && expectInt(setpointsOfUnit(s, 2).size(), 1, "装置 2 下的遥设数", error);
}

/* 遥设的整数列写文本，装载失败并报出表名、主键和列名；恢复后装载成功。 */
bool checkSetpointTypeError(arp::db::Database &db, QString *error) {
    QString sqlError;
    if (!db.exec(QStringLiteral("UPDATE \"ARPSET\" SET \"POINTID\" = 'p1' WHERE \"YSSIGNALID\" = 2"),
                 &sqlError)) {
        *error = QString::fromUtf8("注入遥设错误失败: %1").arg(sqlError);
        return false;
    }
    if (!expectLoadFails(db, "遥设整数列类型错误",
                         QStringList() << QStringLiteral("ARPSET") << QStringLiteral("YSSIGNALID=2")
                                       << QStringLiteral("POINTID"),
                         error)) {
        return false;
    }
    if (!db.exec(QStringLiteral("UPDATE \"ARPSET\" SET \"POINTID\" = 6002 WHERE \"YSSIGNALID\" = 2"),
                 &sqlError)) {
        *error = QString::fromUtf8("恢复遥设 2 失败: %1").arg(sqlError);
        return false;
    }
    return true;
}

/* 计算量、自定义函数与量纲：单独的装载函数（不在 load() 里）；
 * 按列名取值给出类型、NULL 和不认识的列。 */
bool checkCalculationsAndUnits(arp::db::Database &db, const ConfigSnapshot &s, QString *error) {
    QString sqlError;
    if (!db.exec(QStringLiteral("INSERT INTO \"STDVALUNIT\" (\"VALUNITID\", \"VALUNITNAME\") "
                                "VALUES (2, '合成量纲2')"),
                 &sqlError)
        || !db.exec(QStringLiteral("INSERT INTO \"STDVALUNIT\" (\"VALUNITID\", \"VALUNITNAME\", "
                                   "\"TAGINFO\") VALUES (1, '合成量纲1', '')"),
                    &sqlError)
        || !db.execParams(QStringLiteral("INSERT INTO \"RTCALCULATION\" (\"CALCID\", \"SITEID\", "
                                         "\"SIGNALTYPE\", \"SIGNALID\", \"EXPRESSION\") "
                                         "VALUES (7, 1, 1, 2, ?)"),
                          QList<DbParam>() << DbParam::bytes(QByteArray("a\0b", 3)), &sqlError)) {
        *error = QString::fromUtf8("写入计算量与量纲失败: %1").arg(sqlError);
        return false;
    }
    /* 自定义函数：两行倒着插，一行表达式是带 0 字节的二进制，一行表达式和说明是 NULL。 */
    if (!db.execParams(QStringLiteral("INSERT INTO \"FUNCTABLE\" (\"FUNCID\", \"NAME\", \"VARTYPE\", "
                                      "\"DATATYPE\", \"EXPRESSION\") VALUES (12, '合成函数二', 'x', 1, ?)"),
                       QList<DbParam>() << DbParam::bytes(QByteArray("f\0x", 3)), &sqlError)
        || !db.exec(QStringLiteral("INSERT INTO \"FUNCTABLE\" (\"FUNCID\", \"NAME\") VALUES (11, '合成函数一')"),
                    &sqlError)) {
        *error = QString::fromUtf8("写入自定义函数失败: %1").arg(sqlError);
        return false;
    }
    ConfigLoader loader;
    QList<ConfigRow<arp::RTCALCULATION>> calcs;
    QList<ConfigRow<arp::STDVALUNIT>> units;
    QList<ConfigRow<arp::FUNCTABLE>> functions;
    if (!loader.loadCalculations(db, &calcs, error) || !loader.loadValueUnits(db, &units, error)
        || !loader.loadFunctions(db, &functions, error)) {
        return false;
    }
    if (!expectInt(functions.size(), 2, "FUNCTABLE 行数", error)
        || !expectInt(functions.at(0).row.FUNCID, 11, "自定义函数按 FUNCID 升序", error)
        || !expectText(functions.at(1).row.NAME, QStringLiteral("合成函数二"), "函数 12 名", error)
        || !expectInt(functions.at(1).row.DATATYPE, 1, "函数 12 返回值类型", error)
        || !expectTrue(functions.at(1).row.EXPRESSION == QByteArray("f\0x", 3)
                           && !functions.at(1).isNull(QStringLiteral("EXPRESSION")),
                       "函数表达式按字节装载", error)
        || !expectTrue(functions.at(0).isNull(QStringLiteral("EXPRESSION"))
                           && functions.at(0).isNull(QStringLiteral("EXPLAIN"))
                           && functions.at(0).row.EXPRESSION.isEmpty(),
                       "函数 11 的表达式、说明为 NULL", error)) {
        return false;
    }
    if (!expectInt(calcs.size(), 1, "RTCALCULATION 行数", error)
        || !expectInt(units.size(), 2, "STDVALUNIT 行数", error)) {
        return false;
    }
    const ConfigRow<arp::RTCALCULATION> &calc = calcs.at(0);
    const ConfigRow<arp::RTANALOG> *analog = findAnalog(s, 1);
    const ConfigRow<arp::RTANALOG> *nullValue = findAnalog(s, 2);
    return expectInt(units.at(0).row.VALUNITID, 1, "量纲按主键升序", error)
        && expectText(units.at(1).row.VALUNITNAME, QStringLiteral("合成量纲2"), "量纲 2 名", error)
        && expectTrue(units.at(1).isNull(QStringLiteral("TAGINFO"))
                          && !units.at(0).isNull(QStringLiteral("TAGINFO")),
                      "量纲标签的 NULL 与空串", error)
        && expectTrue(calc.row.EXPRESSION == QByteArray("a\0b", 3), "计算表达式按字节装载", error)
        && expectTrue(calc.isNull(QStringLiteral("MIDCODE")) && calc.isNull(QStringLiteral("EQUIPID")),
                      "计算量的可空列为 NULL", error)
        && expectTrue(columnValue(calc, QStringLiteral("SIGNALID")).toLongLong() == 2
                          && columnValue(calc, QStringLiteral("EXPRESSION")).toByteArray().size() == 3
                          && !columnValue(calc, QStringLiteral("MIDCODE")).isValid(),
                      "计算量按列名取值", error)
        && expectTrue(analog != nullptr && nullValue != nullptr, "遥测 1、2 应能找到", error)
        && expectTrue(columnValue(*analog, QStringLiteral("REALVALUE")).type() == QVariant::Double
                          && columnValue(*analog, QStringLiteral("REALVALUE")).toDouble() == 12.5
                          && columnValue(*analog, QStringLiteral("YCSIGNALNAME")).toString()
                                 == QStringLiteral("测试遥测1")
                          && columnValue(*analog, QStringLiteral("UNITID")).type()
                                 == QVariant::LongLong,
                      "遥测按列名取值的类型与值", error)
        && expectTrue(!columnValue(*nullValue, QStringLiteral("REALVALUE")).isValid()
                          && !columnValue(*analog, QStringLiteral("NOSUCHCOLUMN")).isValid(),
                      "NULL 列与不认识的列给无效值", error)
        && expectTrue(columnValue(s.digitals.at(0), QStringLiteral("YXSIGNALNAME")).toString()
                              == QStringLiteral("测试遥信1")
                          && columnValue(s.controls.at(0), QStringLiteral("TRIPPOINTID")).toLongLong()
                                 == 2
                          && columnValue(s.powers.at(0), QStringLiteral("SCALE")).toDouble() == 1.0,
                      "遥信、遥控、遥脉按列名取值", error);
}

/* 装置模板与 IEC 61850 六张配置表：各插 1 行，核对主键装载、BLOB 与 findUnitModel。 */
bool insertIec61850Rows(arp::db::Database &db, QString *error) {
    QList<DbParam> model;
    model << DbParam::integerParam(6001) << DbParam::text(QStringLiteral("合成61850模板"))
          << DbParam::integerParam(0) << DbParam::integerParam(0) << DbParam::integerParam(6)
          << DbParam::integerParam(0) << DbParam::integerParam(0)
          << DbParam::text(QStringLiteral("合成厂家"))
          << DbParam::text(QStringLiteral("IED_TPL"))
          << DbParam::bytes(QByteArray("SCL\0BIN", 7))
          << DbParam::text(QStringLiteral("ARCBNO=1;BRCBNO=2"));
    if (!db.execParams(QStringLiteral(
                           "INSERT INTO \"CFGUNITMODEL\" (\"UNITMODELID\", \"UNITMODELNAME\", "
                           "\"BHEVENTTERMINALSTART\", \"BHSELFTERMINALSTART\", \"UNITTYPE\", "
                           "\"SUPPORTOPERPROP\", \"VIRTUALFLAG\", \"COMPANYNAME\", "
                           "\"SERVERNAME61850\", \"ICDFILE\", \"RESINFO\") "
                           "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"),
                       model, error)) {
        return false;
    }
    return db.exec(QStringLiteral("INSERT INTO \"LDTABLE61850\" (\"ID\", \"MODELID\", \"LDREF\") "
                                  "VALUES (1, 6001, 'IED_TPLPROT')"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"RCBTABLE61850\" (\"ID\", \"MODELID\", \"LDNAME\", "
                                  "\"RCBNAME\", \"DATASETNAME\") "
                                  "VALUES (1, 6001, 'IED_TPLPROT', 'LLN0$BR$brcbTrip01', 'dsTrip')"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"GOCBTABLE61850\" (\"ID\", \"MODELID\", \"LDNAME\", "
                                  "\"GOCBNAME\", \"DATASETNAME\", \"APPID\") "
                                  "VALUES (1, 6001, 'IED_TPLPROT', 'LLN0$GO$gocb01', 'dsGoose', '0001')"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"SGCBTABLE61850\" (\"ID\", \"DEVICEID\", \"LDNAME\", "
                                  "\"SGCBNAME\", \"MODELID\") "
                                  "VALUES (1, 1, 'IED_TPLPROT', 'LLN0$SP$SGCB', 6001)"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"VARASSOCTABLE61850\" (\"ID\", \"SCADALINKID\", "
                                  "\"DEVICEID\", \"MODELID\", \"APPDATATYPE\", \"MMSVARNAME\", "
                                  "\"MMSDATATYPE\", \"DATASETNAME\", \"MMSLEVEL\") "
                                  "VALUES (1, 1, 1, 6001, 2, 'IED_TPLPROT/MMXU1$MX$PhV$phsA$cVal$mag$f', "
                                  "7, 'dsAin', '1,0,1,1,1')"),
                   error)
        && db.exec(QStringLiteral("INSERT INTO \"SOEASSOCTABLE61850\" (\"ID\", \"SCADALINKID\", "
                                  "\"DEVICEID\", \"MODELID\", \"DATASETNAME\", \"STATEIDX\", "
                                  "\"STVALLEVEL\", \"QLEVEL\", \"TLEVEL\") "
                                  "VALUES (1, 1, 1, 6001, 'dsTrip', 0, '1,0,1', '1,0,2', '1,0,3')"),
                   error);
}

bool checkIec61850Tables(const ConfigSnapshot &s, QString *error) {
    const ConfigRow<arp::CFGUNITMODEL> *model = findUnitModel(s, 6001);
    return expectInt(s.unitModels.size(), 1, "CFGUNITMODEL 行数", error)
        && expectTrue(model != nullptr, "findUnitModel 应能找到 6001", error)
        && expectInt(model->row.UNITTYPE, 6, "模板 UNITTYPE", error)
        && expectText(model->row.SERVERNAME61850, QStringLiteral("IED_TPL"), "模板 SERVERNAME61850",
                      error)
        && expectTrue(model->row.ICDFILE == QByteArray("SCL\0BIN", 7),
                      "模板 ICDFILE 含 0 字节应原样装载", error)
        && expectText(model->row.RESINFO, QStringLiteral("ARCBNO=1;BRCBNO=2"), "模板 RESINFO", error)
        && expectInt(s.iec61850Lds.size(), 1, "LDTABLE61850 行数", error)
        && expectText(s.iec61850Lds.at(0).row.LDREF, QStringLiteral("IED_TPLPROT"), "LDREF", error)
        && expectInt(s.iec61850Rcbs.size(), 1, "RCBTABLE61850 行数", error)
        && expectText(s.iec61850Rcbs.at(0).row.RCBNAME, QStringLiteral("LLN0$BR$brcbTrip01"),
                      "RCBNAME", error)
        && expectInt(s.iec61850Gocbs.size(), 1, "GOCBTABLE61850 行数", error)
        && expectText(s.iec61850Gocbs.at(0).row.APPID, QStringLiteral("0001"), "GOCB APPID", error)
        && expectInt(s.iec61850Sgcbs.size(), 1, "SGCBTABLE61850 行数", error)
        && expectText(s.iec61850Sgcbs.at(0).row.SGCBNAME, QStringLiteral("LLN0$SP$SGCB"),
                      "SGCBNAME", error)
        && expectInt(s.iec61850VarAssocs.size(), 1, "VARASSOCTABLE61850 行数", error)
        && expectText(s.iec61850VarAssocs.at(0).row.MMSLEVEL, QStringLiteral("1,0,1,1,1"),
                      "VARASSOC MMSLEVEL", error)
        && expectInt(s.iec61850SoeAssocs.size(), 1, "SOEASSOCTABLE61850 行数", error)
        && expectText(s.iec61850SoeAssocs.at(0).row.STVALLEVEL, QStringLiteral("1,0,1"),
                      "SOEASSOC STVALLEVEL", error);
}

/* 记录级按主键精确装载：去重、忽略非正与不存在主键、空集合直接返回空。 */
bool checkLoadByIds(arp::db::Database &db, QString *error) {
    ConfigLoader loader;
    QList<ConfigRow<arp::RTANALOG>> analogs;
    const QVector<qint64> queryIds = QVector<qint64>() << 3 << 1 << 3 << 0 << -5 << 999999;
    if (!loader.loadAnalogsByIds(db, queryIds, &analogs, error)) {
        return false;
    }
    if (!expectTrue(analogs.size() == 2 && analogs.at(0).row.YCSIGNALID == 1
                        && analogs.at(1).row.YCSIGNALID == 3,
                    "loadAnalogsByIds 去重按主键升序返回命中的行", error)) {
        return false;
    }
    QList<ConfigRow<arp::RTDIGITAL>> emptyDigitals;
    if (!loader.loadDigitalsByIds(db, QVector<qint64>(), &emptyDigitals, error)
        || !expectTrue(emptyDigitals.isEmpty(), "空主键集合返回空列表", error)) {
        return false;
    }
    QList<ConfigRow<arp::CFGSITE>> sites;
    if (!loader.loadSitesByIds(db, QVector<qint64>() << 1, &sites, error)
        || !expectTrue(sites.size() == 1 && sites.at(0).row.SITEID == 1,
                       "loadSitesByIds 命中厂站 1", error)) {
        return false;
    }
    // CFG-06：主键为 0 的合法记录不应被 loadTableByIds 过滤丢弃；OPERTIMEOUT=NULL 时 operateTimeoutSeconds 返 false。
    if (!db.exec(QStringLiteral("INSERT INTO \"CFGSITE\" (\"SITEID\", \"SITENAME\", \"SITETYPE\") "
                                "VALUES (0, '零号厂站', 1)"),
                 error)) {
        return false;
    }
    QList<ConfigRow<arp::CFGSITE>> zeroSites;
    const bool zeroLoaded = loader.loadSitesByIds(db, QVector<qint64>() << 0, &zeroSites, error);
    QString cleanupErr;
    db.exec(QStringLiteral("DELETE FROM \"CFGSITE\" WHERE \"SITEID\" = 0"), &cleanupErr);
    if (!zeroLoaded
        || !expectTrue(zeroSites.size() == 1 && zeroSites.at(0).row.SITEID == 0,
                       "loadSitesByIds 支持主键 0", error)) {
        return false;
    }
    ConfigSnapshot nullTimeoutSnap;
    ConfigRow<arp::SYSINFOTABLE> nullSysRow;
    nullSysRow.nullColumns << QStringLiteral("OPERTIMEOUT");
    nullTimeoutSnap.sysInfo << nullSysRow;
    qint64 dummySec = 99;
    if (!expectTrue(!operateTimeoutSeconds(nullTimeoutSnap, &dummySec) && dummySec == 99,
                    "OPERTIMEOUT 为 NULL 时 operateTimeoutSeconds 应返回 false", error)) {
        return false;
    }
    return true;
}

} // namespace

int runConfigLoadCheck(const QString &driverPath, const QString &schemaPath,
                       const QString &fixturePath) {
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("config_load.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("config_load.ini"));

    arp::db::Database db;
    QString error;
    if (!openDatabase(db, driverPath, dbPath, iniPath, &error)
        || !buildDatabase(db, schemaPath, fixturePath, &error)) {
        return fail(error);
    }

    ConfigLoader loader;
    /* 系统运行参数：合成的一行，遥控超时 30 秒。SERVERMODE 与 CONTROLSTATE 是非空无缺省列。 */
    QList<DbParam> sysParams;
    sysParams << DbParam::integerParam(1) << DbParam::integerParam(0) << DbParam::integerParam(0)
              << DbParam::integerParam(30) << DbParam::integerParam(1) << DbParam::integerParam(2);
    if (!db.execParams(QStringLiteral("INSERT INTO \"SYSINFOTABLE\" (\"ID\", \"SERVERMODE\", "
                                      "\"CONTROLSTATE\", \"OPERTIMEOUT\", \"ANETYXID\", \"BNETYXID\") "
                                      "VALUES (?, ?, ?, ?, ?, ?)"), sysParams, &error)) {
        return fail(QString::fromUtf8("写入系统参数失败: %1").arg(error));
    }
    if (!insertRuntimeRows(db, &error)) {
        return fail(QString::fromUtf8("写入运行决策表失败: %1").arg(error));
    }
    if (!insertDispatchRows(db, &error)) {
        return fail(QString::fromUtf8("写入调度转发表失败: %1").arg(error));
    }
    if (!insertSetpointRows(db, &error)) {
        return fail(QString::fromUtf8("写入遥设表失败: %1").arg(error));
    }
    if (!insertIec61850Rows(db, &error)) {
        return fail(QString::fromUtf8("写入 61850 表失败: %1").arg(error));
    }
    ConfigSnapshot snapshot;
    if (!loader.load(db, &snapshot, &error)) {
        return fail(QString::fromUtf8("装载失败: %1").arg(error));
    }
    if (!checkCounts(snapshot, &error) || !checkValues(snapshot, &error)
        || !checkNullAndEmpty(snapshot, &error) || !checkLookups(snapshot, &error)
        || !checkSysInfo(snapshot, &error) || !checkRuntimeTables(snapshot, &error)
        || !checkDispatchTables(snapshot, &error)
        || !checkSetpoints(snapshot, &error) || !checkIec61850Tables(snapshot, &error)
        || !checkSetpointTypeError(db, &error)
        || !checkBinaryColumn(db, &error) || !checkTypeErrors(db, &error)
        || !checkDecisionColumns(db, &error) || !checkCalculationsAndUnits(db, snapshot, &error)
        || !checkLoadByIds(db, &error)
        || !checkSemicolonScript(db, QDir(tempDir.path()).filePath(QStringLiteral("semicolon.sql")), &error)) {
        return fail(error);
    }
    db.close();
    return 0;
}

/* 命令行入口的逻辑。--help、--version 输出到 stdout 并返回 0。 */
int runConfigLoadCheckMain(const QStringList &args) {
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            printUsage();
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            std::printf("%s\n", kVersionText);
            return 0;
        }
    }
    if (args.size() != 4) {
        return fail(QStringLiteral("参数个数不对，用 --help 查看用法"));
    }
    const int rc = runConfigLoadCheck(args.at(1), args.at(2), args.at(3));
    if (rc == 0) {
        std::printf("arp_config_load_check ok\n");
    }
    return rc;
}

} // namespace config
} // namespace arp

int main(int argc, char **argv) {
    QCoreApplication application(argc, argv);
    return arp::config::runConfigLoadCheckMain(QCoreApplication::arguments());
}
