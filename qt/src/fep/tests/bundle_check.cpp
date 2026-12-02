// arp_fep_bundle_check：分离前置压缩配置包（.arpfep）与无数据库实时库启动自检。
// 用法：arp_fep_bundle_check <arp_db_sqlite 驱动> <01_schema.sql> <arp_mod_rtdbmng>
// 覆盖：
//   1. RTNODEINFO 多前置节点（NODEALIAID=101、102）+ 中心节点（NODEALIAID=1）查询；
//   2. 按 NODEALIAID 隔离导出 .arpfep：节点 101 仅含自身端口、装置、四遥与 ARPSET，不含节点 102；
//   3. 压缩包往返编码/解码与 SHA-256 校验，单字节篡改被拒绝且不破坏现有 active.arpfep；
//   4. FepBundleStore 原子切换（v1 -> v2 备份 previous.arpfep）与一键回滚恢复 v1；
//   5. BundlePortSource 无数据库装载与点表/控制目标集合核对；
//   6. arp_mod_rtdbmng --fep-bundle 完全无数据库建段，容量与配置版本号与配置包一致。

#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/front/bundle_port_source.h"
#include "arp/front/fep_bundle.h"
#include "arp/proto_debug/monitor_types.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QProcess>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QRandomGenerator>
#include <QtCore/QTemporaryDir>
#include <QtCore/QTextStream>
#include <QtCore/QThread>

#include <cmath>
#include <cstdio>

namespace {

const char kProgramName[] = "arp_fep_bundle_check";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char* name)
{
    ++g_checks;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        ++g_failed;
    }
}

void expectEq(long long actual, long long expected, const char* name)
{
    ++g_checks;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        ++g_failed;
    }
}

bool writeDbIni(const QString& path, const QString& driverPath, const QString& dbFile)
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    const QString text =
        QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
            .arg(driverPath, dbFile);
    return f.write(text.toUtf8()) > 0;
}

bool execSql(arp::db::Database& db, const QString& sql)
{
    QString err;
    if (!db.exec(sql, &err)) {
        std::fprintf(stderr, "%s: SQL FAIL: %s -> %s\n", kProgramName, sql.toUtf8().constData(),
                     err.toUtf8().constData());
        return false;
    }
    return true;
}

bool seedMultiNodeDatabase(arp::db::Database& db)
{
    const qint64 modbusProto = arp::proto_debug::kProtocolIdModbusTcp;
    const QStringList stmts =
        QStringList()
        << QStringLiteral("INSERT INTO CFGSITE (SITEID, SITENAME, SITETYPE) VALUES (1, '测试风电场', 1)")
        << QStringLiteral("INSERT INTO CFGBAY (BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG) VALUES (1, '1号集电线', 1, 0)")
        << QStringLiteral("INSERT INTO CFGBAY (BAYID, BAYNAME, SITEID, ABNORMALFLASHFLAG) VALUES (2, '2号集电线', 1, 0)")
        << QStringLiteral("INSERT INTO CFGEQUIP (EQUIPID, EQUIPNAME, BAYID, EQUIPTYPE) VALUES (1, '1号逆变器设备', 1, 1)")
        << QStringLiteral("INSERT INTO CFGEQUIP (EQUIPID, EQUIPNAME, BAYID, EQUIPTYPE) VALUES (2, '2号逆变器设备', 2, 1)")
        << QStringLiteral("INSERT INTO STDVALUNIT (VALUNITID, VALUNITNAME) VALUES (1, 'MW')")
        << QStringLiteral("INSERT INTO PROTOCOLS (ID, PROTOCOLID, PROTOCOLNAME) VALUES (1, %1, 'Modbus TCP')")
               .arg(modbusProto)
        << QStringLiteral(
               "INSERT INTO RTNODEINFO (NODEID, NODEALIAID, NODENAME, NODEALIANAME, SITEID, "
               "NODETYPE, HOSTSLAVEPROP, NODEIP1, NODEIP2, BDOUBLENET, ABFLAG) VALUES "
               "(1, 1, 'srv-main', '中心主机', 1, 1, 1, '127.0.0.1', '127.0.0.1', 1, 0)")
        << QStringLiteral(
               "INSERT INTO RTNODEINFO (NODEID, NODEALIAID, NODENAME, NODEALIANAME, SITEID, "
               "NODETYPE, HOSTSLAVEPROP, NODEIP1, NODEIP2, BDOUBLENET, ABFLAG) VALUES "
               "(2, 101, 'fep-01', '前置1号', 1, 2, 0, '127.0.0.1', '127.0.0.1', 1, 0)")
        << QStringLiteral(
               "INSERT INTO RTNODEINFO (NODEID, NODEALIAID, NODENAME, NODEALIANAME, SITEID, "
               "NODETYPE, HOSTSLAVEPROP, NODEIP1, NODEIP2, BDOUBLENET, ABFLAG) VALUES "
               "(3, 102, 'fep-02', '前置2号', 1, 2, 0, '127.0.0.1', '127.0.0.1', 1, 0)")
        // 前置 101 的板卡、端口、装置、四遥、ARPSET
        << QStringLiteral("INSERT INTO CFGSECTION (SECTID, SECTNAME, NODEALIAID, SEQINNODE, SECTTYPE) "
                          "VALUES (11, '前置1网口板', 101, 0, 0)")
        << QStringLiteral(
               "INSERT INTO CFGCOMMPORT (PORTID, PORTNAME, SITEID, NODEALIAID, SECTID, PORTINSECTID, "
               "PORTLOGICID, PORTTYPE, PORTUSAGE, PORTPROTOCOLID, IFOPENED, POLLINGINTV, "
               "PARANETADDR, PARANETPORT, RESINFO) VALUES (1011, 'FEP1-ETH1', 1, 101, 11, 1, 1011, "
               "6, 1, %1, 1, 50, '127.0.0.1', 15021, 'CSPERIOD=0;FRAMEINTV=1')")
               .arg(modbusProto)
        << QStringLiteral(
               "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, UNITOPERPROP, "
               "RETURNTYPE, NODEALIAID, SECTID, MAINPORTINSECTID, PORTLOGICID, COMMADDR, POWERON, "
               "IPA, PORTA, RESINFO) VALUES (1010, '1号逆变器', 1, 1, 1, 1, 0, 101, 11, 1, 1011, 1, "
               "1, '127.0.0.1', 15021, "
               "'YC=03,0000,1,1,0,0,0,0;YX=03,0010,1,1,4,0,0;YT=06,0020,1,1,0,0;YT=06,0021,1,2,0,0')")
        << QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, ALARMTOP, "
               "ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, "
               "LINKYSID, SCALE, SCOPE, YCMAXVALUE) VALUES "
               "(10101, '1号有功功率', 1, 1, 0, 0, 0, 101, 1010, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
               "0, 0, 0.1, 0, 1, 0, 0, 0, 10104, 10105, 1, 0, 0)")
        << QStringLiteral(
               "INSERT INTO RTDIGITAL (YXSIGNALID, YXSIGNALNAME, SITEID, BAYID, EQUIPID, PROPERTY, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTTYPE, POINTID, ALARMFLAGOPEN, "
               "ALARMFLAGCLOSE, CALCID, ALWAYSONOFF, OPENALWAYSONOFF, CLOSEALWAYSONOFF) VALUES "
               "(10102, '1号并网状态', 1, 1, 1, 0, 0, 101, 1010, 1, 0, 1, 0, 0, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO RTPOWER (YMSIGNALID, YMSIGNALNAME, SITEID, BAYID, EQUIPID, NODEALIAID, "
               "UNITID, UNITMODELID, POINTID, PROPERTY, TYPE, INITVALUE, MAXVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, STOREMODE, SCALE) VALUES "
               "(10103, '1号发电量', 1, 1, 1, 101, 1010, 1, 1, 0, 0, 0, 0, 0, 1, 0, 1, 0, 0, 1)")
        << QStringLiteral(
               "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
               "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
               "CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, "
               "NEEDWFCHECK, YKALLOWSTOP) VALUES "
               "(10104, '1号人工设点', 1, 1, 1, 101, 1010, 1, 1, 0, 0, 6, 0, 1, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO ARPSET (YSSIGNALID, YSSIGNALNAME, SITEID, BAYID, EQUIPID, CHANNELTYPE, "
               "NODEALIAID, UNITLOGICID, UNITID, UNITMODELID, CPUADR, SEQINNODE, POINTID, "
               "NEEDCHECKVALUE) VALUES (10105, '1号自动有功设点', 1, 1, 1, 0, 101, 1010, 1010, 1, "
               "0, 2, 2, 0)")
        // 前置 102 的板卡、端口、装置、四遥（用于核对严格隔离）
        << QStringLiteral("INSERT INTO CFGSECTION (SECTID, SECTNAME, NODEALIAID, SEQINNODE, SECTTYPE) "
                          "VALUES (12, '前置2网口板', 102, 0, 0)")
        << QStringLiteral(
               "INSERT INTO CFGCOMMPORT (PORTID, PORTNAME, SITEID, NODEALIAID, SECTID, PORTINSECTID, "
               "PORTLOGICID, PORTTYPE, PORTUSAGE, PORTPROTOCOLID, IFOPENED, PARANETADDR, PARANETPORT) "
               "VALUES (1021, 'FEP2-ETH1', 1, 102, 12, 1, 1021, 6, 1, %1, 1, '127.0.0.1', 15022)")
               .arg(modbusProto)
        << QStringLiteral(
               "INSERT INTO RTUNITINFO (UNITID, UNITNAME, SITEID, BAYID, UNITMODELID, UNITOPERPROP, "
               "RETURNTYPE, NODEALIAID, SECTID, MAINPORTINSECTID, PORTLOGICID, COMMADDR, POWERON, "
               "IPA, PORTA) VALUES (1020, '2号逆变器', 1, 2, 1, 1, 0, 102, 12, 1, 1021, 1, 1, "
               "'127.0.0.1', 15022)")
        << QStringLiteral(
               "INSERT INTO RTANALOG (YCSIGNALID, YCSIGNALNAME, SITEID, BAYID, PROPERTY, SIGNALGRADE, "
               "TYPE, NODEALIAID, UNITID, UNITMODELID, POINTID, ALARMAVAILBLE, ALARMTOP, "
               "ALARMTOPDEATH, ALARMBOTTOM, ALARMBOTTOMDEATH, ALARMGRADE, ALARMHITOP, "
               "ALARMHITOPDEATH, ALARMLOWBOTTOM, ALARMLOWBOTTOMDEATH, ALARMCHANGEVALUE, PTORCT, "
               "TIMESPARA, ADDPARA, SIGUNITNAMEID, SENSITY, CALCID, STOREMODE, LINKCTRLID, "
               "SCALE, SCOPE, YCMAXVALUE) VALUES "
               "(10201, '2号有功功率', 1, 2, 0, 0, 0, 102, 1020, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
               "0, 0, 1, 0, 1, 0, 0, 0, 0, 1, 0, 0)")
        << QStringLiteral(
               "INSERT INTO RTCONTROL (CTRLSIGNALID, CTRLSIGNALNAME, SITEID, BAYID, EQUIPID, "
               "NODEALIAID, UNITID, UNITMODELID, CLOSEPOINTID, TRIPPOINTID, STOPPOINTID, "
               "CONTROLTYPE, CONDITIONEXPID, CLOSESEQINNODE, TRIPSEQINNODE, NEEDCHECKSTATE, "
               "NEEDWFCHECK, YKALLOWSTOP) VALUES "
               "(10204, '2号人工设点', 1, 2, 2, 102, 1020, 1, 1, 0, 0, 6, 0, 1, 0, 0, 0, 0)")
        << QStringLiteral(
               "INSERT INTO CFGMODIFYINDEXLOG (ID, INDEXID, MODIFYTIME, MODIFYCONTENT, SAVEHISTORY, "
               "MODIFYUSER, SAVEUSER, INDEXTYPE) VALUES "
               "(1, 42, '2026-12-02 09:00:00', 'init', 0, 'ops', 'ops', 0)");

    for (int i = 0; i < stmts.size(); ++i) {
        if (!execSql(db, stmts.at(i))) {
            return false;
        }
    }
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);

    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--help")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral(
                "用法：arp_fep_bundle_check <arp_db_sqlite 驱动> <01_schema.sql> <arp_mod_rtdbmng>\n");
            return 0;
        }
        if (args.at(i) == QLatin1String("--version")) {
            QTextStream out(stdout);
            out.setCodec("UTF-8");
            out << QStringLiteral("arp_fep_bundle_check 1.0\n");
            return 0;
        }
    }

    if (args.size() < 4) {
        std::fprintf(stderr, "%s: 需要 <arp_db_sqlite> <01_schema.sql> <arp_mod_rtdbmng>\n",
                     kProgramName);
        return 2;
    }

    const QString sqliteDriver = args.at(1);
    const QString schemaSql = args.at(2);
    const QString rtdbModule = args.at(3);

    QTemporaryDir tmpDir;
    expectTrue(tmpDir.isValid(), "tmp_dir_valid");
    if (!tmpDir.isValid()) {
        return 1;
    }

    const QString dbFile = tmpDir.filePath(QStringLiteral("fep_bundle_test.sqlite"));
    const QString dbIni = tmpDir.filePath(QStringLiteral("database.ini"));
    expectTrue(writeDbIni(dbIni, sqliteDriver, dbFile), "write_db_ini");

    {
        arp::db::Database db;
        QString err;
        expectTrue(db.loadFromIni(dbIni, &err), "db_load_ini");
        expectTrue(db.open(&err), "db_open");
        expectTrue(db.execScript(schemaSql, nullptr, &err), "db_exec_schema");
        expectTrue(seedMultiNodeDatabase(db), "db_seed_multi_node");
        db.close();
    }

    // 1. 节点枚举。
    QVector<arp::front::FepNodeEndpoint> nodes;
    QString err;
    expectTrue(arp::front::FepBundle::listNodesFromDatabase(dbIni, &nodes, &err), "list_nodes");
    expectEq(nodes.size(), 3, "node_count_3");

    // 2. 按 NODEALIAID 隔离导出。
    arp::front::FepBundle b101;
    expectTrue(arp::front::FepBundle::exportFromDatabase(
                   dbIni, 101, QStringLiteral("tester"), QStringLiteral("v1"), &b101, &err),
               "export_node_101");
    expectEq(b101.meta.nodeAliaId, 101, "b101_node_alia");
    expectEq(b101.meta.dbConfigVersion, 42, "b101_db_version");
    expectEq(b101.ports.size(), 1, "b101_port_count");
    expectEq(b101.ports.isEmpty() ? 0 : b101.ports.first().port.PORTID, 1011, "b101_port_id");
    expectEq(static_cast<long long>(b101.ownedAnalogIds().size()), 1, "b101_owned_yc");
    expectEq(b101.ownedAnalogIds().empty() ? 0 : b101.ownedAnalogIds().front(), 10101, "b101_yc_id");
    expectEq(static_cast<long long>(b101.ownedDigitalIds().size()), 1, "b101_owned_yx");
    expectEq(static_cast<long long>(b101.ownedPowerIds().size()), 1, "b101_owned_ym");
    expectEq(static_cast<long long>(b101.ownedControlTargets().size()), 2, "b101_owned_targets_rtcontrol_and_arpset");

    arp::front::FepBundle b102;
    expectTrue(arp::front::FepBundle::exportFromDatabase(
                   dbIni, 102, QStringLiteral("tester"), QStringLiteral("v1"), &b102, &err),
               "export_node_102");
    expectEq(b102.ports.size(), 1, "b102_port_count");
    expectEq(b102.ports.isEmpty() ? 0 : b102.ports.first().port.PORTID, 1021, "b102_port_id");
    expectEq(b102.ownedAnalogIds().empty() ? 0 : b102.ownedAnalogIds().front(), 10201, "b102_yc_id");

    // 3. 加密认证二进制（ARPFEP2\0）往返、不可读性、随机密文与防篡改/防降级检验。
    QString shaV1;
    QString shaV1Again;
    const QByteArray rawV1 = b101.encode(&shaV1);
    const QByteArray rawV1Again = b101.encode(&shaV1Again);
    expectTrue(rawV1.startsWith(QByteArray("ARPFEP2\0", 8)), "bundle_magic_v2");
    expectEq(shaV1.size(), 64, "bundle_sha256_len");
    expectTrue(shaV1 == shaV1Again, "bundle_sha256_deterministic");
    expectTrue(rawV1 != rawV1Again, "bundle_ciphertext_randomized");
    // 不可人工可读：落盘字节中不得包含明文 IP、端口名、点名、JSON 键名或明文 zlib 头。
    expectTrue(!rawV1.contains("127.0.0.1"), "bundle_no_plaintext_ip");
    expectTrue(!rawV1.contains("FEP1-ETH1"), "bundle_no_plaintext_port");
    expectTrue(!rawV1.contains(QStringLiteral("1号有功功率").toUtf8()), "bundle_no_plaintext_signal");
    expectTrue(!rawV1.contains("analogPoints"), "bundle_no_json_keys");
    expectTrue(!rawV1.contains("ARPFEP1"), "bundle_no_legacy_magic");

    arp::front::FepBundle decodedV1;
    expectTrue(arp::front::FepBundle::decode(rawV1, &decodedV1, &err), "bundle_decode_v1");
    expectEq(decodedV1.meta.formatVersion, 2, "bundle_format_v2");
    expectTrue(decodedV1.meta.sha256 == shaV1, "bundle_sha_match");
    expectEq(decodedV1.ports.size(), 1, "decoded_port_count");
    expectEq(decodedV1.catalog.analogs.size(), 1, "decoded_catalog_yc");
    expectTrue(!decodedV1.ports.isEmpty() && decodedV1.ports.first().controls.size() == 2,
               "decoded_controls_roundtrip");
    expectTrue(!decodedV1.ports.isEmpty() && !decodedV1.ports.first().modbusUnits.isEmpty()
                   && !decodedV1.ports.first().modbusUnits.first().model.rawRules.isEmpty(),
               "decoded_modbus_rules_roundtrip");

    // 拒绝明文 JSON 与旧版 ARPFEP1 格式。
    arp::front::FepBundle rejectedOut;
    expectTrue(!arp::front::FepBundle::decode(QByteArray("{\"meta\":{\"formatVersion\":1}}"),
                                              &rejectedOut, &err),
               "plain_json_rejected");
    expectTrue(!arp::front::FepBundle::decode(QByteArray("ARPFEP1\0", 8) + QByteArray(64, '\x01'),
                                              &rejectedOut, &err),
               "legacy_v1_rejected");

    // 头部标志位与密文/认证码单比特篡改全部被拒。
    QByteArray tampered = rawV1;
    tampered[tampered.size() - 1] = static_cast<char>(tampered[tampered.size() - 1] ^ 0x01);
    expectTrue(!arp::front::FepBundle::decode(tampered, &rejectedOut, &err), "tamper_mac_rejected");
    QByteArray tamperedHeader = rawV1;
    tamperedHeader[9] = static_cast<char>(tamperedHeader[9] ^ 0x02);
    expectTrue(!arp::front::FepBundle::decode(tamperedHeader, &rejectedOut, &err),
               "tamper_flags_rejected");
    QByteArray tamperedBody = rawV1;
    tamperedBody[50] = static_cast<char>(tamperedBody[50] ^ 0x80);
    expectTrue(!arp::front::FepBundle::decode(tamperedBody, &rejectedOut, &err),
               "tamper_ciphertext_rejected");

    // 站内密钥（ChaCha20 + HMAC-SHA256）加密认证与防降级检验。
    const QByteArray siteKey("fep-check-site-secret-2026");
    const QByteArray wrongKey("fep-check-wrong-secret-2026");
    QByteArray keyedRaw;
    QString keyedSha;
    expectTrue(b101.encodeWithSecret(siteKey, true, &keyedRaw, &keyedSha, &err),
               "bundle_encode_site_key");
    expectTrue(keyedSha == shaV1, "bundle_site_key_same_content_sha");
    arp::front::FepBundle keyedDecoded;
    expectTrue(arp::front::FepBundle::decodeWithSecret(keyedRaw, siteKey, true, &keyedDecoded,
                                                       &err),
               "bundle_decode_site_key_ok");
    expectTrue(keyedDecoded.meta.siteKeyProtected, "bundle_site_key_flag_true");
    expectTrue(!arp::front::FepBundle::decodeWithSecret(keyedRaw, wrongKey, false, &rejectedOut,
                                                        &err),
               "bundle_decode_wrong_site_key_rejected");
    expectTrue(!arp::front::FepBundle::decodeWithSecret(keyedRaw, QByteArray(), false, &rejectedOut,
                                                        &err),
               "bundle_decode_missing_site_key_rejected");
    expectTrue(!arp::front::FepBundle::decodeWithSecret(rawV1, siteKey, false, &rejectedOut, &err),
               "bundle_downgrade_rejected_when_key_set");
    expectTrue(!arp::front::FepBundle::decodeWithSecret(rawV1, QByteArray(), true, &rejectedOut,
                                                        &err),
               "bundle_downgrade_rejected_when_key_required");

    // 携带五防表二进制往返校验。
    arp::front::FepBundle wfBundle = b101;
    wfBundle.hasWfTables = true;
    arp::CFGWFRULE wfRule;
    wfRule.ID = 7;
    wfRule.RULEID = 701;
    wfRule.SITEID = 1;
    wfRule.WFEQUIPSN = QStringLiteral("QF101");
    wfRule.RULETYPE = 1;
    wfRule.WFEXP = QStringLiteral("YX10102==0");
    wfRule.VALID = 1;
    wfBundle.wfTables.rules.append(wfRule);
    QByteArray wfRaw;
    expectTrue(wfBundle.encodeWithSecret(siteKey, true, &wfRaw, nullptr, &err),
               "bundle_wf_encode");
    expectTrue(!wfRaw.contains("QF101") && !wfRaw.contains("YX10102"),
               "bundle_wf_no_plaintext");
    arp::front::FepBundle wfDecoded;
    expectTrue(arp::front::FepBundle::decodeWithSecret(wfRaw, siteKey, true, &wfDecoded, &err),
               "bundle_wf_decode");
    expectTrue(wfDecoded.hasWfTables && wfDecoded.wfTables.rules.size() == 1
                   && wfDecoded.wfTables.rules.first().WFEXP == QStringLiteral("YX10102==0"),
               "bundle_wf_rules_match");

    // 4. FepBundleStore 原子应用 v1 -> v2 + 篡改不破坏 + 回滚恢复 v1。
    const QString storeDir = tmpDir.filePath(QStringLiteral("fep_store"));
    arp::front::FepBundleStore store(storeDir);
    arp::front::FepBundle applied;
    expectTrue(store.applyBytes(rawV1, &applied, &err), "store_apply_v1");
    expectTrue(store.hasActive(), "store_has_active_v1");
    expectTrue(!store.hasPrevious(), "store_no_previous_yet");

    arp::front::FepBundle b101V2 = b101;
    b101V2.meta.dbConfigVersion = 43;
    b101V2.meta.note = QStringLiteral("v2");
    QString shaV2;
    const QByteArray rawV2 = b101V2.encode(&shaV2);
    expectTrue(store.applyBytes(rawV2, &applied, &err), "store_apply_v2");
    expectTrue(store.hasPrevious(), "store_has_previous_after_v2");
    expectEq(applied.meta.dbConfigVersion, 43, "store_active_is_v2");

    // 篡改包必须被拒，active 仍是 v2。
    expectTrue(!store.applyBytes(tampered, &applied, &err), "store_reject_tamper");
    arp::front::FepBundle checkActive;
    expectTrue(store.loadActive(&checkActive, &err), "store_load_still_v2");
    expectEq(checkActive.meta.dbConfigVersion, 43, "store_active_untouched_v2");

    // 回滚恢复 v1。
    arp::front::FepBundle restored;
    expectTrue(store.rollback(&restored, &err), "store_rollback_to_v1");
    expectEq(restored.meta.dbConfigVersion, 42, "store_restored_v1_ver");
    expectTrue(restored.meta.sha256 == shaV1, "store_restored_v1_sha");

    // 5. BundlePortSource 无数据库装载。
    arp::front::BundlePortSource portSource(store.activePath());
    QVector<arp::front::PortConfig> loadedPorts;
    QVector<arp::front::PortConfig> loadedForwards;
    expectTrue(portSource.loadChannels(&loadedPorts, &loadedForwards, &err),
               "bundle_port_source_load");
    expectEq(loadedPorts.size(), 1, "bundle_port_source_count");
    expectEq(loadedPorts.isEmpty() ? 0 : loadedPorts.first().controls.size(), 2,
             "bundle_port_source_controls");

    // 6. arp_mod_rtdbmng --fep-bundle 无数据库建段。
    const QString uniqInst =
        QStringLiteral("fepb_%1_%2")
            .arg(QCoreApplication::applicationPid())
            .arg(QRandomGenerator::global()->generate() & 0xFFFFu);
    QString program;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(
        rtdbModule,
        QStringList() << QStringLiteral("--instance") << uniqInst
                      << QStringLiteral("--fep-bundle") << store.activePath(),
        &program, &launchArgs);

    QProcess rtdbProc;
    rtdbProc.start(program, launchArgs);
    expectTrue(rtdbProc.waitForStarted(5000), "rtdb_bundle_started");

    bool ready = false;
    QByteArray stdoutBuf;
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (waitTimer.elapsed() < 8000 && rtdbProc.state() == QProcess::Running) {
        if (rtdbProc.waitForReadyRead(100)) {
            stdoutBuf.append(rtdbProc.readAllStandardOutput());
            if (stdoutBuf.contains("ARP_READY")) {
                ready = true;
                break;
            }
        }
    }
    expectTrue(ready, "rtdb_bundle_arp_ready");

    if (ready) {
        const arp::rtdb::WriteStatus st =
            arp::rtdb::RtdbMng::instance().attachShared(uniqInst.toStdString());
        expectEq(static_cast<long long>(st), static_cast<long long>(arp::rtdb::kOk),
                 "rtdb_bundle_attach");
        if (st == arp::rtdb::kOk) {
            const arp::rtdb::Capacity cap = arp::rtdb::RtdbMng::instance().capacity();
            expectTrue(cap.analogPoints >= 1 && cap.digitalPoints >= 1 && cap.autoSetpointSlots >= 1,
                       "rtdb_bundle_capacity_valid");
            const arp::rtdb::ConfigStamp stamp = arp::rtdb::RtdbMng::instance().configStamp();
            expectEq(static_cast<long long>(stamp.generation), 1, "rtdb_bundle_config_gen_1");
            expectEq(static_cast<long long>(stamp.version), 42, "rtdb_bundle_config_ver_42");
            arp::rtdb::RtdbMng::instance().close();
        }
    }

    rtdbProc.terminate();
    if (!rtdbProc.waitForFinished(3000)) {
        rtdbProc.kill();
        rtdbProc.waitForFinished(2000);
    }

    // 7. arp_mod_rtdbmng --fep-bundle 在站内密钥（ARP_FEP_KEY）启用下的正确解密与错密钥拒绝。
    const QString keyedPath = tmpDir.filePath(QStringLiteral("keyed.arpfep"));
    {
        QFile kf(keyedPath);
        expectTrue(kf.open(QIODevice::WriteOnly | QIODevice::Truncate)
                       && kf.write(keyedRaw) == keyedRaw.size(),
                   "write_keyed_bundle_file");
    }

    auto runRtdbWithKey = [&](const QByteArray& envKey, bool requireKey,
                              qint64* versionOut, QByteArray* stderrOut) -> bool {
        const QString inst =
            QStringLiteral("fepk_%1_%2")
                .arg(QCoreApplication::applicationPid())
                .arg(QRandomGenerator::global()->generate() & 0xFFFFu);
        QString prog;
        QStringList lArgs;
        arp::core::resolveServiceLaunch(
            rtdbModule,
            QStringList() << QStringLiteral("--instance") << inst
                          << QStringLiteral("--fep-bundle") << keyedPath,
            &prog, &lArgs);
        QProcess proc;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove(QStringLiteral("ARP_FEP_KEY"));
        env.remove(QStringLiteral("ARP_NETBUS_SECRET"));
        env.remove(QStringLiteral("ARP_FEP_REQUIRE_KEY"));
        if (!envKey.isEmpty()) {
            env.insert(QStringLiteral("ARP_FEP_KEY"), QString::fromUtf8(envKey));
        }
        if (requireKey) {
            env.insert(QStringLiteral("ARP_FEP_REQUIRE_KEY"), QStringLiteral("1"));
        }
        proc.setProcessEnvironment(env);
        proc.start(prog, lArgs);
        if (!proc.waitForStarted(5000)) {
            return false;
        }
        bool isReady = false;
        QByteArray outBuf;
        QByteArray errBuf;
        QElapsedTimer wt;
        wt.start();
        while (wt.elapsed() < 8000 && proc.state() == QProcess::Running) {
            if (proc.waitForReadyRead(100)) {
                outBuf.append(proc.readAllStandardOutput());
                errBuf.append(proc.readAllStandardError());
                if (outBuf.contains("ARP_READY")) {
                    isReady = true;
                    break;
                }
            }
        }
        if (isReady && arp::rtdb::RtdbMng::instance().attachShared(inst.toStdString())
                           == arp::rtdb::kOk) {
            if (versionOut != nullptr) {
                *versionOut = arp::rtdb::RtdbMng::instance().configStamp().version;
            }
            arp::rtdb::RtdbMng::instance().close();
        }
        proc.terminate();
        if (!proc.waitForFinished(3000)) {
            proc.kill();
            proc.waitForFinished(2000);
        }
        errBuf.append(proc.readAllStandardError());
        if (stderrOut != nullptr) {
            *stderrOut = errBuf;
        }
        return isReady;
    };

    qint64 keyedVer = -1;
    QByteArray keyedErr;
    expectTrue(runRtdbWithKey(siteKey, true, &keyedVer, &keyedErr), "rtdb_keyed_started");
    expectEq(keyedVer, 42, "rtdb_keyed_version_42");

    qint64 wrongKeyVer = -1;
    QByteArray wrongKeyErr;
    expectTrue(runRtdbWithKey(wrongKey, true, &wrongKeyVer, &wrongKeyErr),
               "rtdb_wrong_key_fallback_started");
    expectEq(wrongKeyVer, 0, "rtdb_wrong_key_did_not_load_bundle");
    expectTrue(wrongKeyErr.contains("HMAC-SHA256"), "rtdb_wrong_key_reported_hmac_error");

    std::printf("%s: %d checks, %d failed\n", kProgramName, g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
