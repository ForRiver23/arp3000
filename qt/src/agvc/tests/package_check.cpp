// arp_agvc_package_check：加密防篡改二进制策略包（ARPCTL2\0 / ARPRST2\0）、静态校验器、
// SQLite 单事务发布（AGVCADJUSTOBJ + FILECONF + HTAGVCFILE + OnlineModifyLog）、
// 冷启动快照（不递增改库版本）、HTVQCLOG + HTLOCALID.VQCID 单列推进与三级挂牌闭锁加载自检。

#include "arp/agvc/package.h"
#include "arp/agvc/store.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {

const char kProgramName[] = "arp_agvc_package_check";
int g_passed = 0;
int g_failed = 0;

void check(bool cond, const char* msg)
{
    if (cond) {
        ++g_passed;
    } else {
        ++g_failed;
        std::fprintf(stderr, "%s: FAIL: %s\n", kProgramName, msg);
    }
}

qint64 scalar(arp::db::Database* db, const QString& sql)
{
    QList<arp::DbRow> rows;
    QString err;
    if (!db->queryRows(sql, QList<arp::DbParam>(), &rows, &err) || rows.isEmpty() ||
        rows.first().isEmpty() || rows.first().first().isNull()) {
        return -1;
    }
    return rows.first().first().toInteger(-1);
}

arp::agvc::ObjectPackage makeSamplePackage()
{
    using namespace arp::agvc;
    ObjectPackage pkg;
    pkg.objectId = 201;
    pkg.objectName = QStringLiteral("光伏升压站AGC_秘密策略");
    pkg.objectType = AdjustObjHybrid;
    pkg.siteId = 1;
    pkg.siteName = QStringLiteral("示例新能源站");
    pkg.debugMode = false;
    pkg.remoteMode = true;
    pkg.gridPYcId = 1001;
    pkg.gridQYcId = 1002;
    pkg.gridVYcId = 1003;
    pkg.gridFreqYcId = 1004;
    pkg.gridBreakerYxId = 2001;
    pkg.emergencyStopYxId = 2002;

    pkg.agc.enabled = true;
    pkg.agc.targetSource = AgcTargetSource::Dispatch;
    pkg.agc.allocPolicy = AgcAllocPolicy::EqualMargin;
    pkg.agc.scheduleTargetMw = 25.5;
    pkg.agc.pMinStationMw = 0.0;
    pkg.agc.pMaxStationMw = 50.0;
    pkg.agc.deadbandMw = 0.25;
    pkg.agc.rampMwPerMin = 45.0;
    pkg.agc.kp = 0.6;
    pkg.agc.ki = 0.12;
    pkg.agc.integralLimitMw = 15.0;
    pkg.agc.periodMs = 1000;

    pkg.avc.enabled = true;
    pkg.avc.mode = AvcMode::Voltage;
    pkg.avc.pqPolicy = PqConflictPolicy::VoltageEmergencyYield;
    pkg.avc.targetVoltageKv = 35.2;
    pkg.avc.vMinKv = 32.0;
    pkg.avc.vMaxKv = 38.0;
    pkg.avc.vEmergLowKv = 33.0;
    pkg.avc.vEmergHighKv = 37.2;

    pkg.pfr.mode = PfrMode::Software;
    pkg.pfr.nominalFreqHz = 50.0;
    pkg.pfr.deadbandHz = 0.03;
    pkg.pfr.droopRatio = 0.03;
    pkg.pfr.maxDeltaPMw = 8.0;
    pkg.pfr.softwarePeriodMs = 50;

    pkg.virtualPoints.virtualUnitId = 900;
    pkg.virtualPoints.agcTargetKind = arp::rtdb::SetpointTargetArpSet;
    pkg.virtualPoints.agcTargetCmdId = 8001;
    pkg.virtualPoints.avcTargetKind = arp::rtdb::SetpointTargetArpSet;
    pkg.virtualPoints.avcTargetCmdId = 8002;
    pkg.virtualPoints.agcEnableCmdId = 8101;
    pkg.virtualPoints.activePTargetYcId = 9001;
    pkg.virtualPoints.lockMaskYcId = 9010;
    pkg.virtualPoints.packageCrcYcId = 9011;
    pkg.virtualPoints.agcOnYxId = 9101;

    UnitConfig u1;
    u1.unitId = 1;
    u1.equipId = 101;
    u1.bayId = 11;
    u1.siteId = 1;
    u1.name = QStringLiteral("储能PCS_1号");
    u1.kind = UnitKind::Pcs;
    u1.priority = 10;
    u1.fastEthernetPcs = true;
    u1.pMeasYcId = 1101;
    u1.qMeasYcId = 1102;
    u1.onlineYxId = 2101;
    u1.pSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    u1.pSetTargetId = 7101;
    u1.pSetControlType = arp::scada::control_type::SetpointFloat;
    u1.qSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    u1.qSetTargetId = 7102;
    u1.qSetControlType = arp::scada::control_type::SetpointFloat;
    u1.pRated = 20.0;
    u1.pMin = -20.0;
    u1.pMax = 20.0;
    u1.qMin = -10.0;
    u1.qMax = 10.0;
    u1.sRated = 22.0;

    UnitConfig u2 = u1;
    u2.unitId = 2;
    u2.equipId = 102;
    u2.name = QStringLiteral("光伏逆变器_2号");
    u2.kind = UnitKind::Inverter;
    u2.fastEthernetPcs = false;
    u2.pMeasYcId = 1201;
    u2.qMeasYcId = 1202;
    u2.onlineYxId = 2201;
    u2.pSetTargetKind = arp::rtdb::SetpointTargetControl;
    u2.pSetTargetId = 7201;
    u2.pSetControlType = arp::scada::control_type::SetpointFloat;
    u2.qSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    u2.qSetTargetId = 7202;
    u2.pRated = 30.0;
    u2.pMin = 0.0;
    u2.pMax = 30.0;
    u2.sRated = 32.0;

    pkg.units.append(u1);
    pkg.units.append(u2);
    return pkg;
}

void testBinaryPackageSecurity(const QString& tempDir)
{
    using namespace arp::agvc;
    const ObjectPackage orig = makeSamplePackage();

    QByteArray blob1;
    QByteArray blob2;
    quint32 crc1 = 0, crc2 = 0;
    QString sha1, sha2, err;
    check(PackageCodec::encodePackageWithSecret(orig, QByteArray(), false, &blob1, &crc1, &sha1,
                                                    &err),
          "encodePackage default secret succeeds");
    check(PackageCodec::encodePackageWithSecret(orig, QByteArray(), false, &blob2, &crc2, &sha2,
                                                    &err),
          "second encodePackage succeeds");

    check(blob1.size() > 64 && blob1.startsWith(QByteArray("ARPCTL2\0", 8)),
          "encoded package starts with binary ARPCTL2 magic");
    check(blob1 != blob2, "repeated encodes use fresh random nonce/salt (opaque ciphertext)");
    check(crc1 == crc2 && crc1 != 0u && sha1 == sha2 && sha1.size() == 64,
          "canonical CRC32 and SHA-256 are deterministic across randomized ciphertexts");
    check(!blob1.contains(orig.objectName.toUtf8()) &&
              !blob1.contains(orig.units.at(0).name.toUtf8()) &&
              !blob1.contains("objectId") && !blob1.contains("agc"),
          "binary package leaks zero plaintext names or JSON keys");

    ObjectPackage decoded;
    check(PackageCodec::decodePackageWithSecret(blob1, QByteArray(), false, &decoded, &err),
          "decodePackage roundtrip succeeds");
    check(decoded.objectId == orig.objectId && decoded.objectName == orig.objectName &&
              decoded.units.size() == 2 && decoded.units.at(0).fastEthernetPcs &&
              std::fabs(decoded.agc.scheduleTargetMw - 25.5) < 1e-6 &&
              decoded.avc.pqPolicy == PqConflictPolicy::VoltageEmergencyYield &&
              decoded.pfr.mode == PfrMode::Software && decoded.crc32 == crc1 &&
              decoded.sha256 == sha1 && !decoded.siteKeyProtected,
          "decoded ObjectPackage matches original field-for-field");

    // [AGVC-05] 易变运行开关（AGCISON/AVCISON/AGVCISDEBUG）变更不影响策略 CRC32/SHA-256；静态参数变更则更新。
    {
        ObjectPackage toggled = orig;
        toggled.agc.enabled = !orig.agc.enabled;
        toggled.avc.enabled = !orig.avc.enabled;
        toggled.debugMode = !orig.debugMode;
        QByteArray togBlob;
        quint32 togCrc = 0;
        QString togSha;
        ObjectPackage togDec;
        check(PackageCodec::encodePackageWithSecret(toggled, QByteArray(), false, &togBlob,
                                                    &togCrc, &togSha, &err) &&
                  PackageCodec::decodePackageWithSecret(togBlob, QByteArray(), false, &togDec,
                                                        &err) &&
                  togCrc == crc1 && togSha == sha1 && togDec.crc32 == crc1 &&
                  togDec.agc.enabled == toggled.agc.enabled &&
                  togDec.avc.enabled == toggled.avc.enabled &&
                  togDec.debugMode == toggled.debugMode,
              "[AGVC-05] strategy CRC32/SHA-256 excludes volatile runtime switches while preserving payload");

        ObjectPackage staticChanged = orig;
        staticChanged.agc.deadbandMw = orig.agc.deadbandMw + 0.1;
        check(PackageCodec::computePackageCrc32(staticChanged) != crc1,
              "[AGVC-05] static strategy parameter edit updates CRC32");
    }

    // 关键偏移单比特篡改全部拒收
    const int tamperOffsets[] = {0, 7, 12, 24, blob1.size() / 2, blob1.size() - 1};
    bool allTamperRejected = true;
    for (int i = 0; i < 6; ++i) {
        QByteArray bad = blob1;
        bad[tamperOffsets[i]] = static_cast<char>(bad[tamperOffsets[i]] ^ 0x01);
        ObjectPackage dummy;
        QString tErr;
        if (PackageCodec::decodePackageWithSecret(bad, QByteArray(), false, &dummy, &tErr)) {
            allTamperRejected = false;
        }
    }
    check(allTamperRejected, "single-bit tamper at header/salt/ciphertext/MAC rejected");

    // 明文 JSON 严禁降级接受
    ObjectPackage jsonDummy;
    check(!PackageCodec::decodePackageWithSecret(
              QByteArray("{\"objectId\":201,\"units\":[]}"), QByteArray(), false, &jsonDummy, &err),
          "plaintext JSON rejected without downgrade");

    // 站内密钥保护 + 防降级 + 错密钥拒绝
    const QByteArray siteKey("station-test-secret-key-2026");
    const QByteArray wrongKey("wrong-secret-key-2026");
    QByteArray sealedSite;
    quint32 crcSite = 0;
    QString shaSite;
    check(PackageCodec::encodePackageWithSecret(orig, siteKey, true, &sealedSite, &crcSite,
                                                    &shaSite, &err),
          "encodePackageWithSecret with site key succeeds");
    check(crcSite == crc1 && shaSite == sha1,
          "site-key protected package preserves canonical CRC32 and SHA-256");

    ObjectPackage decSite;
    check(PackageCodec::decodePackageWithSecret(sealedSite, siteKey, true, &decSite, &err) &&
              decSite.siteKeyProtected,
          "site-key protected package decodes with matching key");
    check(!PackageCodec::decodePackageWithSecret(sealedSite, wrongKey, true, &decSite, &err),
          "wrong site key rejected");
    check(!PackageCodec::decodePackageWithSecret(blob1, siteKey, true, &decSite, &err),
          "anti-downgrade rejects default-key package when requireSiteKey=true");

    // 文件读写往返
    const QString filePath = QDir(tempDir).filePath(QStringLiteral("test_obj.arpctl"));
    check(PackageCodec::savePackageFile(filePath, orig, &err), "savePackageFile succeeds");
    ObjectPackage fromFile;
    check(PackageCodec::loadPackageFile(filePath, &fromFile, &err) &&
              fromFile.crc32 == crc1,
          "loadPackageFile roundtrip matches CRC32");

    // RuntimeSnapshot (ARPRST2\0) 往返与防篡改
    RuntimeSnapshot snap;
    snap.objectId = 201;
    snap.agcOn = true;
    snap.avcOn = true;
    snap.debugMode = false;
    snap.remoteMode = true;
    snap.activePTargetMw = 18.75;
    snap.activeAvcTarget = 35.15;
    snap.agcIntegralMw = 2.25;
    snap.avcIntegralMvar = -1.5;
    snap.agcRampedTargetMw = 17.0;
    snap.savedAtUtcMs = 1700000123000LL;

    QByteArray snapBytes;
    check(PackageCodec::encodeRuntimeSnapshot(snap, &snapBytes, &err) &&
              snapBytes.startsWith(QByteArray("ARPRST2\0", 8)),
          "encodeRuntimeSnapshot succeeds with ARPRST2 magic");
    RuntimeSnapshot snapDec;
    check(PackageCodec::decodeRuntimeSnapshot(snapBytes, &snapDec, &err) &&
              snapDec.objectId == 201 && std::fabs(snapDec.activePTargetMw - 18.75) < 1e-6 &&
              std::fabs(snapDec.avcIntegralMvar + 1.5) < 1e-6,
          "decodeRuntimeSnapshot roundtrip matches");
    snapBytes[snapBytes.size() - 2] = static_cast<char>(snapBytes[snapBytes.size() - 2] ^ 0x80);
    check(!PackageCodec::decodeRuntimeSnapshot(snapBytes, &snapDec, &err),
          "tampered RuntimeSnapshot rejected");
}

void seedValidationTables(arp::db::Database* db)
{
    QString err;
    auto execSql = [&](const QString& sql) {
        if (!db->exec(sql, &err)) {
            std::fprintf(stderr, "%s: seed SQL failed: %s\n", kProgramName,
                         err.toUtf8().constData());
        }
    };
    auto insertYc = [&](qint64 id, const QString& name, qint64 unitId, qint64 calcId) {
        execSql(QStringLiteral(
                    "INSERT INTO \"RTANALOG\" ("
                    "\"YCSIGNALID\", \"YCSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", "
                    "\"PROPERTY\", \"SIGNALGRADE\", \"TYPE\", \"NODEALIAID\", \"UNITID\", "
                    "\"UNITMODELID\", \"POINTID\", \"ALARMAVAILBLE\", \"ALARMTOP\", "
                    "\"ALARMTOPDEATH\", \"ALARMBOTTOM\", \"ALARMBOTTOMDEATH\", \"ALARMGRADE\", "
                    "\"ALARMHITOP\", \"ALARMHITOPDEATH\", \"ALARMLOWBOTTOM\", "
                    "\"ALARMLOWBOTTOMDEATH\", \"ALARMCHANGEVALUE\", \"PTORCT\", \"TIMESPARA\", "
                    "\"ADDPARA\", \"SIGUNITNAMEID\", \"SENSITY\", \"CALCID\", \"STOREMODE\", "
                    "\"LINKCTRLID\", \"SCALE\", \"SCOPE\", \"YCMAXVALUE\") "
                    "VALUES (%1, '%2', 1, 11, 101, 0, 1, 1, 1, %3, 1, %1, 0, 0, 0, 0, 0, 0, "
                    "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, %4, 0, 0, 0, 0, 0)")
                    .arg(id)
                    .arg(name)
                    .arg(unitId)
                    .arg(calcId));
    };
    auto insertYx = [&](qint64 id, const QString& name, qint64 unitId, qint64 calcId) {
        execSql(QStringLiteral(
                    "INSERT INTO \"RTDIGITAL\" ("
                    "\"YXSIGNALID\", \"YXSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", "
                    "\"PROPERTY\", \"TYPE\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
                    "\"POINTTYPE\", \"POINTID\", \"ALARMFLAGOPEN\", \"ALARMFLAGCLOSE\", "
                    "\"CALCID\", \"ALWAYSONOFF\", \"OPENALWAYSONOFF\", \"CLOSEALWAYSONOFF\") "
                    "VALUES (%1, '%2', 1, 11, 101, 0, 1, 1, %3, 1, 0, %1, 0, 0, %4, 0, 0, 0)")
                    .arg(id)
                    .arg(name)
                    .arg(unitId)
                    .arg(calcId));
    };

    execSql(QStringLiteral("INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", \"ABNORMALFLASHFLAG\") VALUES (11, '间隔1', 1, 0)"));
    execSql(QStringLiteral("INSERT INTO \"CFGBAY\" (\"BAYID\", \"BAYNAME\", \"SITEID\", \"ABNORMALFLASHFLAG\") VALUES (12, '间隔2', 2, 0)"));
    execSql(QStringLiteral("INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") VALUES (101, 'PCS1', 11)"));
    execSql(QStringLiteral("INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") VALUES (102, 'INV2', 11)"));
    execSql(QStringLiteral("INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") VALUES (201, 'BAY_EQ', 12)"));

    insertYc(1001, QStringLiteral("GridP"), 1, 0);
    insertYc(1002, QStringLiteral("GridQ"), 1, 0);
    insertYc(1003, QStringLiteral("GridV"), 1, 0);
    insertYc(1004, QStringLiteral("GridF"), 1, 0);
    insertYc(1101, QStringLiteral("U1P"), 1, 0);
    insertYc(1102, QStringLiteral("U1Q"), 1, 0);
    insertYc(1201, QStringLiteral("U2P"), 2, 0);
    insertYc(1202, QStringLiteral("U2Q"), 2, 0);
    insertYc(9001, QStringLiteral("VP_P"), 900, 0);
    insertYc(9010, QStringLiteral("VP_LOCK"), 900, 0);
    insertYc(9011, QStringLiteral("VP_CRC"), 900, 0);
    insertYc(9099, QStringLiteral("CALC_YC"), 900, 55);

    insertYx(2001, QStringLiteral("Breaker"), 1, 0);
    insertYx(2002, QStringLiteral("EStop"), 1, 0);
    insertYx(2101, QStringLiteral("U1On"), 1, 0);
    insertYx(2201, QStringLiteral("U2On"), 2, 0);
    insertYx(9101, QStringLiteral("VP_AGC_ON"), 900, 0);

    execSql(QStringLiteral("INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", \"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") VALUES (7101, 'U1_PSET', 1, 11, 101, 0, 1, 0, 1, 1, 0, 1, 1)"));
    execSql(QStringLiteral("INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", \"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") VALUES (7102, 'U1_QSET', 1, 11, 101, 0, 1, 0, 1, 1, 0, 2, 2)"));
    execSql(QStringLiteral("INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", \"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") VALUES (7202, 'U2_QSET', 1, 11, 102, 0, 1, 0, 2, 1, 0, 3, 3)"));
    execSql(QStringLiteral("INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", \"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") VALUES (8001, 'VP_AGC_TGT', 1, 11, 101, 0, 1, 0, 900, 90, 0, 4, 4)"));
    execSql(QStringLiteral("INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", \"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\") VALUES (8002, 'VP_AVC_TGT', 1, 11, 101, 0, 1, 0, 900, 90, 0, 5, 5)"));
    execSql(QStringLiteral("INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", \"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", \"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"NEEDCHECKSTATE\", \"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES (7201, 'U2_PSET_CTRL', 1, 11, 102, 1, 2, 1, 1, 0, 0, 6, 0, 1, 0, 0, 0, 0)"));
    execSql(QStringLiteral("INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", \"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", \"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"NEEDCHECKSTATE\", \"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES (7999, 'BAD_STEP_CTRL', 1, 11, 102, 1, 2, 1, 2, 0, 0, 7, 0, 2, 0, 0, 0, 0)"));
    execSql(QStringLiteral("INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", \"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", \"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", \"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"NEEDCHECKSTATE\", \"NEEDWFCHECK\", \"YKALLOWSTOP\") VALUES (8101, 'VP_AGC_EN', 1, 11, 101, 1, 900, 90, 3, 0, 0, 0, 0, 3, 0, 0, 0, 0)"));
}

void testValidatorAndStore(const QString& driverPath, const QString& schemaPath,
                           const QString& tempDir)
{
    using namespace arp::agvc;
    const QString iniPath = QDir(tempDir).filePath(QStringLiteral("agvc_pkg.ini"));
    {
        QFile f(iniPath);
        check(f.open(QIODevice::WriteOnly | QIODevice::Text), "create sqlite ini");
        QByteArray content;
        content += "driver=sqlite\nlibrary=" + driverPath.toUtf8() + "\nhost=\nport=0\n";
        content += "database=" + QDir(tempDir).filePath(QStringLiteral("agvc_pkg.db")).toUtf8() +
                   "\nuser=\n";
        f.write(content);
    }

    arp::db::Database db;
    QString err;
    int stmts = 0;
    check(db.loadFromIni(iniPath, &err) && db.open(&err) &&
              db.execScript(schemaPath, &stmts, &err),
          "open sqlite and load full 140-table schema");

    seedValidationTables(&db);

    ValidationCatalog catalog;
    check(Store::loadValidationCatalog(&db, &catalog, &err) && catalog.populated,
          "loadValidationCatalog succeeds");

    ObjectPackage validPkg = makeSamplePackage();
    QVector<ValidationIssue> issues;
    check(PackageValidator::validate(validPkg, catalog, &issues),
          "PackageValidator accepts valid package against DB catalog");

    // 拦截 CALCID > 0 的计算量作虚装置返送输出
    ObjectPackage calcConflict = validPkg;
    calcConflict.virtualPoints.activePTargetYcId = 9099;
    issues.clear();
    check(!PackageValidator::validate(calcConflict, catalog, &issues),
          "PackageValidator rejects CALCID>0 point as virtual output");

    // 拦截禁区 CONTROLTYPE (RegulatingStep=7)
    ObjectPackage badCtrl = validPkg;
    badCtrl.units[1].pSetTargetId = 7999;
    badCtrl.units[1].pSetControlType = -1;
    issues.clear();
    check(!PackageValidator::validate(badCtrl, catalog, &issues),
          "PackageValidator rejects forbidden RegulatingStep RTCONTROL target");

    // 拦截重复控制目标
    ObjectPackage dupTarget = validPkg;
    dupTarget.units[1].pSetTargetKind = arp::rtdb::SetpointTargetArpSet;
    dupTarget.units[1].pSetTargetId = 7101;
    issues.clear();
    check(!PackageValidator::validate(dupTarget, catalog, &issues),
          "PackageValidator rejects duplicate unit setpoint targets");

    // [AGVC-07] 即使 !agc.enabled / !avc.enabled，仍必须拦截基础参数非法、虚点命令/输出重复与缺失量测；
    // 且 Store::publishPackage 强制执行静态校验（拒绝非法包落库）。
    {
        ObjectPackage disabledBad = validPkg;
        disabledBad.agc.enabled = false;
        disabledBad.avc.enabled = false;
        disabledBad.agc.pMinStationMw = 100.0;
        disabledBad.agc.pMaxStationMw = 50.0;
        disabledBad.avc.periodMs = 0;
        disabledBad.avc.vEmergLowKv = 37.5;
        disabledBad.avc.vEmergHighKv = 33.0;
        issues.clear();
        check(!PackageValidator::validate(disabledBad, catalog, &issues) && issues.size() >= 3,
              "[AGVC-07] PackageValidator catches invalid base params even when !agc.enabled && !avc.enabled");

        ObjectPackage dupVirtCmd = validPkg;
        dupVirtCmd.virtualPoints.avcTargetKind = dupVirtCmd.virtualPoints.agcTargetKind;
        dupVirtCmd.virtualPoints.avcTargetCmdId = dupVirtCmd.virtualPoints.agcTargetCmdId;
        issues.clear();
        check(!PackageValidator::validate(dupVirtCmd, catalog, &issues),
              "[AGVC-07] PackageValidator rejects duplicate virtual command targets");

        ObjectPackage dupVirtOut = validPkg;
        dupVirtOut.virtualPoints.lockMaskYcId = dupVirtOut.virtualPoints.activePTargetYcId;
        issues.clear();
        check(!PackageValidator::validate(dupVirtOut, catalog, &issues),
              "[AGVC-07] PackageValidator rejects duplicate virtual feedback output YCs");

        ObjectPackage noMeasUnit = validPkg;
        noMeasUnit.units[0].pMeasYcId = 0;
        issues.clear();
        check(!PackageValidator::validate(noMeasUnit, catalog, &issues),
              "[AGVC-07] PackageValidator rejects controllable P unit with pMeasYcId=0");

        qint64 badPubVer = 0;
        QString badPubErr;
        check(!Store::publishPackage(&db, disabledBad, QStringLiteral("调试工"), &badPubVer,
                                     &badPubErr)
                  && scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"AGVCADJUSTOBJ\"")) == 0,
              "[AGVC-07] Store::publishPackage enforces validation before writing DB");
    }

    // 单事务发布策略包：写 AGVCADJUSTOBJ + CFGAGVCPARAM/CFGAGVCVIRTUAL/CFGAGVCUNIT +
    // FILECONF(21) + HTAGVCFILE(1) + CFGMODIFYINDEXLOG
    qint64 ver1 = 0;
    check(Store::publishPackage(&db, validPkg, QStringLiteral("调试工"), &ver1, &err) &&
              ver1 >= 1,
          "publishPackage v1 succeeds atomically");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"AGVCADJUSTOBJ\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 1,
          "AGVCADJUSTOBJ row created");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCPARAM\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 1 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCVIRTUAL\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 1 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 2,
          "CFGAGVCPARAM / CFGAGVCVIRTUAL / CFGAGVCUNIT relational rows created");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"FILECONF\" WHERE \"FILETYPE\" = 21")) == 1,
          "FILECONF(21) package blob stored");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"HTAGVCFILE\" WHERE \"HTAGVCFILETYPE\" = 1")) == 1,
          "HTAGVCFILE(1) publish snapshot archived");
    check(scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\"")) == ver1,
          "OnlineModifyLog recorded publish version in CFGMODIFYINDEXLOG");

    // 校验关系表主库读取与规范 CRC32/SHA-256 逐位一致
    {
        QString expectedSha;
        const quint32 expectedCrc = PackageCodec::computePackageCrc32(validPkg, &expectedSha);
        QVector<LoadedObject> relLoaded;
        check(Store::loadObjects(&db, &relLoaded, &err) && relLoaded.size() == 1 &&
                  relLoaded.at(0).loadedFromRelational &&
                  relLoaded.at(0).package.crc32 == expectedCrc &&
                  relLoaded.at(0).package.sha256 == expectedSha &&
                  relLoaded.at(0).package.units.size() == 2 &&
                  relLoaded.at(0).package.units.at(0).unitId == 1 &&
                  relLoaded.at(0).package.units.at(1).unitId == 2,
              "loadObjects reads from relational tables with exact canonical CRC32 and SHA-256");
    }

    // 同秒再次发布：FILEVERSION 递增、HTAGVCFILE 追加第 2 份历史快照且不撞主键
    ObjectPackage v2Pkg = validPkg;
    v2Pkg.agc.scheduleTargetMw = 32.0;
    qint64 ver2 = 0;
    check(Store::publishPackage(&db, v2Pkg, QStringLiteral("调试工"), &ver2, &err) &&
              ver2 > ver1,
          "publishPackage v2 within same second succeeds");
    check(scalar(&db, QStringLiteral("SELECT \"FILEVERSION\" FROM \"FILECONF\" WHERE \"FILETYPE\" = 21")) == 2,
          "FILECONF(21) FILEVERSION incremented to 2");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"HTAGVCFILE\" WHERE \"HTAGVCFILETYPE\" = 1")) == 2,
          "HTAGVCFILE(1) kept both snapshots without PK collision");

    // 直接 SQL 修改关系表 CFGAGVCPARAM，无需改 FILECONF 即刻生效
    check(db.exec(QStringLiteral("UPDATE \"CFGAGVCPARAM\" SET \"AGCRAMPMWPERMIN\" = 75.0 "
                                 "WHERE \"AGVCADJUSTOBJID\" = 201"),
                  &err),
          "direct SQL UPDATE on CFGAGVCPARAM succeeds");
    {
        ObjectPackage sqlPkg;
        check(Store::loadObjectById(&db, 201, &sqlPkg, &err) &&
                  std::fabs(sqlPkg.agc.rampMwPerMin - 75.0) < 1e-6,
              "direct SQL edit to CFGAGVCPARAM takes effect on load without touching FILECONF");
    }

    // 在线单参数修改：点路径与数据库列名均受支持，并写 OnlineModifyLog 审计明细
    qint64 ver3 = 0;
    qint64 ver4 = 0;
    check(Store::updateParamField(&db, 201, QStringLiteral("agc.deadbandMw"),
                                      QStringLiteral("0.4"), QStringLiteral("现场维护"), &ver3,
                                      &err) &&
              ver3 > ver2,
          "updateParamField supports camelCase dot path");
    check(Store::updateParamField(&db, 201, QStringLiteral("AVCTARGETVOLTAGEKV"),
                                      QStringLiteral("35.5"), QStringLiteral("现场维护"), &ver4,
                                      &err) &&
              ver4 > ver3,
          "updateParamField supports uppercase DB column name");
    {
        ObjectPackage editedPkg;
        check(Store::loadObjectById(&db, 201, &editedPkg, &err) &&
                  std::fabs(editedPkg.agc.deadbandMw - 0.4) < 1e-6 &&
                  std::fabs(editedPkg.avc.targetVoltageKv - 35.5) < 1e-6,
              "updateParamField changes persist and round-trip from CFGAGVCPARAM");
    }

    // 非法在线参数修改全部拦截（不写库、不递增版本）
    qint64 verBad = 0;
    check(!Store::updateParamField(&db, 201, QStringLiteral("agc.pMinStationMw"),
                                       QStringLiteral("999"), QStringLiteral("现场维护"), &verBad,
                                       &err),
          "updateParamField rejects pMinStationMw > pMaxStationMw");
    check(!Store::updateParamField(&db, 201, QStringLiteral("virtual.activePTargetYcId"),
                                       QStringLiteral("9099"), QStringLiteral("现场维护"), &verBad,
                                       &err),
          "updateParamField rejects CALCID>0 point as virtual output");
    check(!Store::updateParamField(&db, 201, QStringLiteral("no.such.param"),
                                       QStringLiteral("1"), QStringLiteral("现场维护"), &verBad,
                                       &err),
          "updateParamField rejects unknown parameter name");
    check(scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\"")) == ver4,
          "rejected updateParamField calls did not advance CFGMODIFYINDEXLOG");

    // 在线增改删可控机组（CFGAGVCUNIT）
    UnitConfig u3 = validPkg.units.at(1);
    u3.unitId = 3;
    u3.name = QStringLiteral("静止无功_SVG3");
    u3.kind = UnitKind::Svg;
    u3.pSetTargetId = 0;
    u3.qSetTargetId = 0;
    u3.pRated = 0.0;
    u3.pMin = 0.0;
    u3.pMax = 0.0;
    u3.qMin = -12.0;
    u3.qMax = 12.0;
    u3.sRated = 12.0;
    qint64 ver5 = 0;
    qint64 ver6 = 0;
    qint64 ver7 = 0;
    check(Store::upsertUnit(&db, 201, u3, QStringLiteral("现场维护"), &ver5, &err) &&
              ver5 > ver4 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 3,
          "upsertUnit inserts new unit row into CFGAGVCUNIT");
    u3.qMax = 15.0;
    check(Store::upsertUnit(&db, 201, u3, QStringLiteral("现场维护"), &ver6, &err) &&
              ver6 > ver5 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 3,
          "upsertUnit updates existing unit in-place without duplicating row");
    check(Store::deleteUnit(&db, 201, 3, QStringLiteral("现场维护"), &ver7, &err) &&
              ver7 > ver6 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCUNIT\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 2,
          "deleteUnit removes unit row and logs OnlineModifyLog");

    // 兼容回退测试：删掉 CFGAGVCPARAM 时自动回退 FILECONF(21)，在线改参数后自动物化关系表
    check(db.exec(QStringLiteral("DELETE FROM \"CFGAGVCPARAM\" WHERE \"AGVCADJUSTOBJID\" = 201"),
                  &err),
          "delete CFGAGVCPARAM to simulate legacy FILECONF-only DB");
    {
        QVector<LoadedObject> fallbackLoaded;
        check(Store::loadObjects(&db, &fallbackLoaded, &err) && fallbackLoaded.size() == 1 &&
                  !fallbackLoaded.at(0).loadedFromRelational &&
                  std::fabs(fallbackLoaded.at(0).package.agc.scheduleTargetMw - 32.0) < 1e-6,
              "loadObjects gracefully falls back to legacy FILECONF(21) when CFGAGVCPARAM absent");
    }
    qint64 ver8 = 0;
    check(Store::updateParamField(&db, 201, QStringLiteral("agc.deadbandMw"),
                                      QStringLiteral("0.3"), QStringLiteral("迁移维护"), &ver8,
                                      &err) &&
              ver8 > ver7 &&
              scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"CFGAGVCPARAM\" WHERE \"AGVCADJUSTOBJID\" = 201")) == 1,
          "updateParamField auto-materializes relational rows for legacy object");

    // 保存冷启动运行态快照：只写 FILECONF(22)，严禁递增 CFGMODIFYINDEXLOG
    RuntimeSnapshot snap;
    snap.objectId = 201;
    snap.agcOn = true;
    snap.avcOn = true;
    snap.activePTargetMw = 31.25;
    snap.agcIntegralMw = 1.75;
    snap.savedAtUtcMs = 1700000200000LL;
    check(Store::saveRuntimeSnapshot(&db, 201, snap, &err), "saveRuntimeSnapshot succeeds");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"FILECONF\" WHERE \"FILETYPE\" = 22")) == 1,
          "FILECONF(22) cold-start snapshot stored");
    check(scalar(&db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\"")) == ver8,
          "saveRuntimeSnapshot did NOT bump CFGMODIFYINDEXLOG");

    // 重新加载对象应同时还原策略包与冷启动快照
    QVector<LoadedObject> loaded;
    check(Store::loadObjects(&db, &loaded, &err) && loaded.size() == 1 &&
              loaded.at(0).loadedFromRelational && loaded.at(0).hasSnapshot &&
              std::fabs(loaded.at(0).snapshot.activePTargetMw - 31.25) < 1e-6 &&
              std::fabs(loaded.at(0).package.agc.scheduleTargetMw - 32.0) < 1e-6 &&
              std::fabs(loaded.at(0).package.agc.deadbandMw - 0.3) < 1e-6,
          "loadObjects restores relational config and cold-start RuntimeSnapshot");

    // HTLOCALID.VQCID 单列推进：预置其他序号列，写 HTVQCLOG 后绝不覆写 COSID/OPERATIONID
    check(db.exec(QStringLiteral(
                      "INSERT INTO \"HTLOCALID\" (\"FAULTCURVEID\", \"VQCID\", \"COSID\", "
                      "\"SOEID\", \"OVERLIMITID\", \"OPERATIONID\") VALUES (7, 10, 88, 99, 77, 66)"),
                  &err),
          "seed HTLOCALID with pre-existing SCADA sequences");

    QVector<VqcLogEntry> logs;
    VqcLogEntry e1;
    e1.siteId = 1;
    e1.siteName = QStringLiteral("示例站");
    e1.deviceId = 201;
    e1.deviceName = QStringLiteral("AGC对象");
    e1.tfUnitName = e1.deviceName;
    e1.adjustSite = 1;
    e1.recType = RecTargetAccept;
    e1.actTactic = ActAgc;
    e1.actResult = QStringLiteral("有功目标受理成功");
    e1.actSet = QStringLiteral("P=32.00MW");
    e1.origStation = QStringLiteral("调度");
    e1.operatorName = QStringLiteral("AGVC");
    e1.utcMs = 1700000300000LL;
    logs.append(e1);
    logs.append(e1);
    check(Store::appendVqcLogs(&db, logs, &err), "appendVqcLogs succeeds");
    check(scalar(&db, QStringLiteral("SELECT COUNT(*) FROM \"HTVQCLOG\"")) == 2 &&
              scalar(&db, QStringLiteral("SELECT MAX(\"LOCALID\") FROM \"HTVQCLOG\"")) == 12 &&
              scalar(&db, QStringLiteral("SELECT \"VQCID\" FROM \"HTLOCALID\"")) == 12 &&
              scalar(&db, QStringLiteral("SELECT \"COSID\" FROM \"HTLOCALID\"")) == 88 &&
              scalar(&db, QStringLiteral("SELECT \"OPERATIONID\" FROM \"HTLOCALID\"")) == 66,
          "appendVqcLogs advances ONLY HTLOCALID.VQCID and preserves SCADA sequence columns");

    // 三级挂牌加载（设备/间隔/厂站，忽略 BANTYPE=0 与已摘牌）
    check(db.exec(QStringLiteral(
                      "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                      "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") VALUES "
                      "(1, '设备禁操', 0, 3, 64, 32, 1), "
                      "(2, '间隔禁操', 1, 1, 64, 32, 1), "
                      "(3, '仅提示牌', 0, 0, 64, 32, 1)"),
                  &err) &&
              db.exec(QStringLiteral(
                          "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", "
                          "\"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"OVERTIME\") "
                          "VALUES "
                          "(1, 1, 101, 0, 0, 10, 10, 1, NULL), "
                          "(2, 2, 201, 0, 0, 10, 10, 1, NULL), "
                          "(3, 3, 102, 0, 0, 10, 10, 1, NULL), "
                          "(4, 1, 102, 0, 0, 10, 10, 0, '2026-11-30 10:00:00')"),
                      &err),
          "seed active and inactive safety signs");

    ActiveSignBlocks blocks;
    check(Store::loadActiveSignBlocks(&db, &blocks, &err) &&
              blocks.isBlocked(101, 11, 1) &&
              !blocks.isBlocked(102, 11, 1) &&
              blocks.isBlocked(999, 12, 2),
          "loadActiveSignBlocks enforces Equip/Bay blocking and ignores BANTYPE=0 or removed signs");

    // [AGVC-03] fail-closed 挂牌闭锁：缺失模板、未知 BANOBJECT、查无 bayId/siteId 保守封锁 equipId；
    // 机组未填 bayId/siteId（0, 0）时由 CFGEQUIP/CFGBAY 反查归属并命中厂站/间隔挂牌。
    check(db.exec(QStringLiteral(
                      "INSERT INTO \"CFGSIGNMODEL\" (\"SIGNID\", \"SIGNNAME\", \"BANOBJECT\", "
                      "\"BANTYPE\", \"ORGSIZEX\", \"ORGSIZEY\", \"SHOWTYPE\") VALUES "
                      "(4, '未知范围牌', 99, 1, 64, 32, 1), "
                      "(5, '厂站禁操', 2, 1, 64, 32, 1)"),
                  &err) &&
              db.exec(QStringLiteral(
                          "INSERT INTO \"CFGEQUIP\" (\"EQUIPID\", \"EQUIPNAME\", \"BAYID\") "
                          "VALUES (202, 'BAY2_PEER', 12)"),
                      &err) &&
              db.exec(QStringLiteral(
                          "INSERT INTO \"HISSIGNDATA\" (\"ID\", \"MODELID\", \"EQUIPID\", "
                          "\"POINTX\", \"POINTY\", \"SIZEX\", \"SIZEY\", \"SIGNONLINE\", \"OVERTIME\") "
                          "VALUES "
                          "(10, 999, 301, 0, 0, 10, 10, 1, NULL), "
                          "(11, 4, 302, 0, 0, 10, 10, 1, NULL), "
                          "(12, 2, 303, 0, 0, 10, 10, 1, NULL), "
                          "(13, 5, 304, 0, 0, 10, 10, 1, NULL), "
                          "(14, 5, 201, 0, 0, 10, 10, 1, NULL)"),
                      &err),
          "[AGVC-03] seed missing-model, unknown-banObject, unmapped-bay/site, and site signs");

    ActiveSignBlocks failClosedBlocks;
    check(Store::loadActiveSignBlocks(&db, &failClosedBlocks, &err) &&
              failClosedBlocks.isBlocked(301, 0, 0) &&
              failClosedBlocks.isBlocked(302, 0, 0) &&
              failClosedBlocks.isBlocked(303, 0, 0) &&
              failClosedBlocks.isBlocked(304, 0, 0) &&
              failClosedBlocks.isBlocked(202, 0, 0) &&
              !failClosedBlocks.isBlocked(102, 0, 0),
          "[AGVC-03] fail-closed blocks missing model / unknown BANOBJECT / orphan equip and resolves bay/site via CFGEQUIP/CFGBAY");
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    arp::core::Cli cli(kProgramName, "用法：arp_agvc_package_check <arp_db_sqlite> <01_schema.sql>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const std::vector<std::string>& pos = cli.positional();
    if (pos.size() < 2) {
        std::fprintf(stderr, "%s: need <arp_db_sqlite> <01_schema.sql>\n", kProgramName);
        return arp::core::kExitUsage;
    }

    QTemporaryDir tempDir;
    check(tempDir.isValid(), "QTemporaryDir valid");

    testBinaryPackageSecurity(tempDir.path());
    testValidatorAndStore(QString::fromStdString(pos[0]), QString::fromStdString(pos[1]),
                          tempDir.path());

    std::printf("%s: passed=%d failed=%d\n", kProgramName, g_passed, g_failed);
    return g_failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
