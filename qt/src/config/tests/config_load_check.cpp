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

#include "arp_db.h"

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

/* 建库脚本 141 条（139 张表加 2 个视图），合成夹具 16 条。 */
const int kSchemaStatements = 141;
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

bool openDatabase(arp::ArpDb &db, const QString &driverPath, const QString &dbPath,
                  const QString &iniPath, QString *error) {
    if (!writeIni(iniPath, driverPath, dbPath, error)) {
        return false;
    }
    return db.loadFromIni(iniPath, error) && db.open(error);
}

bool buildDatabase(arp::ArpDb &db, const QString &schemaPath, const QString &fixturePath,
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
bool expectLoadFails(arp::ArpDb &db, const char *label, const QStringList &mustContain,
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
bool setUnitBlob(arp::ArpDb &db, const DbParam &value, QString *error) {
    QList<DbParam> params;
    params << value << DbParam::integerParam(1);
    return db.execParams(QStringLiteral("UPDATE \"RTUNITINFO\" SET \"YCYXCHANNELLINKEDINFO\" = ? "
                                        "WHERE \"UNITID\" = ?"),
                         params, error);
}

bool loadUnitBlob(arp::ArpDb &db, bool *isNull, QByteArray *bytes, QString *error) {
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
 * 版本 2 的驱动是必需的，所以这里先核对 apiVersion。
 */
bool checkBinaryColumn(arp::ArpDb &db, QString *error) {
    if (!expectInt(db.apiVersion(), 2, "驱动 ABI 版本", error)) {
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
bool checkTypeErrors(arp::ArpDb &db, QString *error) {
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

} // namespace

int runConfigLoadCheck(const QString &driverPath, const QString &schemaPath,
                       const QString &fixturePath) {
    QTemporaryDir tempDir;
    if (!tempDir.isValid()) {
        return fail(QStringLiteral("无法创建临时目录"));
    }
    const QString dbPath = QDir(tempDir.path()).filePath(QStringLiteral("config_load.sqlite"));
    const QString iniPath = QDir(tempDir.path()).filePath(QStringLiteral("config_load.ini"));

    arp::ArpDb db;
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
    ConfigSnapshot snapshot;
    if (!loader.load(db, &snapshot, &error)) {
        return fail(QString::fromUtf8("装载失败: %1").arg(error));
    }
    if (!checkCounts(snapshot, &error) || !checkValues(snapshot, &error)
        || !checkNullAndEmpty(snapshot, &error) || !checkLookups(snapshot, &error)
        || !checkSysInfo(snapshot, &error) || !checkBinaryColumn(db, &error)
        || !checkTypeErrors(db, &error)) {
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
