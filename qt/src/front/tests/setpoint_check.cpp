// arp_front_setpoint_check：ARPSET 遥设全链路（ConfigPortSource 装载与 RTANALOG.LINKYSID 反工程换算、
// RTCONTROL/ARPSET 同号不撞键、调度转发 SIGTYPE=5 及 C_SE_NA_1/C_SE_NB_1 工程量换算修复、
// 104 采集通道 ARPSET 反工程量编码与 targetKind 回传）端到端自检。

#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/front/control_dispatcher.h"
#include "arp/front/dispatch_convention.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec104_asdu.h"
#include "arp/protocol/iec104_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

using arp::front::ConfigPortSource;
using arp::front::ControlBinding;
using arp::front::ControlDispatcher;
using arp::front::Iec104ForwardChannel;
using arp::front::Iec104PortChannel;
using arp::front::MemoryByteTransport;
using arp::front::PortConfig;
using arp::front::RtdbSink;
using arp::rtdb::CommandValue;
using arp::rtdb::ControlResult;
using arp::rtdb::RtdbMng;

const char kProgramName[] = "arp_front_setpoint_check";
const char kProgramVersion[] = "2.01beta";

int g_checks = 0;
int g_failed = 0;

void expectTrue(bool cond, const char* name)
{
    g_checks += 1;
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char* name)
{
    g_checks += 1;
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

void expectNear(double actual, double expected, double tol, const char* name)
{
    g_checks += 1;
    if (std::fabs(actual - expected) > tol) {
        std::fprintf(stderr, "%s: FAIL %s actual=%.6f expected=%.6f\n", kProgramName, name,
                     actual, expected);
        g_failed += 1;
    }
}

template <typename Pred>
bool pumpUntil(Pred pred, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (true) {
        if (pred()) {
            return true;
        }
        if (timer.elapsed() >= timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

void writeDbIni(const QString& iniPath, const QString& dbPath)
{
    QFile file(iniPath);
    if (file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        QByteArray text;
        text += "driver=sqlite\n";
        text += "library=" + QByteArray(ARP_FRONT_DB_DRIVER) + "\n";
        text += "host=\nport=0\n";
        text += "database=" + dbPath.toUtf8() + "\n";
        text += "user=\n";
        file.write(text);
    }
}

bool execSql(arp::db::Database* db, const char* sql)
{
    QString err;
    if (!db->exec(QString::fromUtf8(sql), &err)) {
        const QByteArray bytes = err.toUtf8();
        std::fprintf(stderr, "%s: SQL error: %s\n", kProgramName, bytes.constData());
        return false;
    }
    return true;
}

bool seedConfigDb(const QString& iniPath)
{
    arp::db::Database db;
    QString err;
    int stmts = 0;
    if (!db.loadFromIni(iniPath, &err) || !db.open(&err)
        || !db.execScript(QString::fromUtf8(ARP_FRONT_DB_SCHEMA), &stmts, &err)) {
        const QByteArray bytes = err.toUtf8();
        std::fprintf(stderr, "%s: schema load failed: %s\n", kProgramName, bytes.constData());
        return false;
    }
    const char* sqls[] = {
        "INSERT INTO \"CFGUNITMODEL\" (\"UNITMODELID\", \"UNITMODELNAME\", "
        "\"BHEVENTTERMINALSTART\", \"BHSELFTERMINALSTART\", \"UNITTYPE\", "
        "\"SUPPORTOPERPROP\", \"VIRTUALFLAG\", \"COMPANYNAME\") "
        "VALUES (10, 'PCS_104', 0, 0, 1, 0, 0, 'TEST')",
        "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", \"SITEID\", "
        "\"SECTID\", \"PORTINSECTID\", \"PORTLOGICID\", \"PORTTYPE\", \"PORTPROTOCOLID\", "
        "\"IFOPENED\", \"PORTUSAGE\", \"PARANETADDR\", \"PARANETPORT\", \"RESINFO\") "
        "VALUES (1, 'P_ACQ_104', 1, 1, 1, 1, 101, 6, 104, 1, 1, '127.0.0.1', 2404, "
        "'SETPOINTTYPE=4;CTRLBURST=6;MANUALHOLDMS=30000')",
        "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", \"SITEID\", "
        "\"SECTID\", \"PORTINSECTID\", \"PORTLOGICID\", \"PORTTYPE\", \"PORTPROTOCOLID\", "
        "\"IFOPENED\", \"PORTUSAGE\", \"PARANETADDR\", \"PARANETPORT\") "
        "VALUES (2, 'P_DISP_104', 1, 1, 1, 2, 102, 6, 104, 1, 0, '127.0.0.1', 0)",
        "INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", \"NODEALIAID\", "
        "\"PORTLOGICID\", \"COMMADDR\", \"UNITMODELID\", \"UNITOPERPROP\", \"RETURNTYPE\", "
        "\"POWERON\", \"PARALLELCONTROLNUM\", \"PARALLELSETNUM\") "
        "VALUES (100, 'PCS1', 1, 1, 101, 1, 10, 0, 0, 1, 2, 4)",
        "INSERT INTO \"RTANALOG\" (\"YCSIGNALID\", \"YCSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"PROPERTY\", \"SIGNALGRADE\", \"TYPE\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", "
        "\"POINTID\", \"ALARMAVAILBLE\", \"ALARMTOP\", \"ALARMTOPDEATH\", \"ALARMBOTTOM\", "
        "\"ALARMBOTTOMDEATH\", \"ALARMGRADE\", \"ALARMHITOP\", \"ALARMHITOPDEATH\", "
        "\"ALARMLOWBOTTOM\", \"ALARMLOWBOTTOMDEATH\", \"ALARMCHANGEVALUE\", \"PTORCT\", "
        "\"TIMESPARA\", \"ADDPARA\", \"SIGUNITNAMEID\", \"SENSITY\", \"CALCID\", \"STOREMODE\", "
        "\"LINKCTRLID\", \"SCALE\", \"SCOPE\", \"YCMAXVALUE\", \"SEQINNODE\", \"LINKYSID\") "
        "VALUES (3001, 'PCS1有功', 1, 1, 0, 0, 0, 1, 100, 10, 16385, 0, 0, 0, 0, 0, 0, 0, 0, 0, "
        "0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 100.0, 32768.0, 100.0, 1, 7001)",
        // 同主键 7001 同时存在于 RTCONTROL 与 ARPSET，验证双键空间完全隔离不撞号。
        "INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", "
        "\"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", "
        "\"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"STOPSEQINNODE\", \"NEEDCHECKSTATE\", "
        "\"NEEDWFCHECK\", \"YKALLOWSTOP\") "
        "VALUES (7001, 'PCS1开关', 1, 1, 1, 1, 100, 10, 1001, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0)",
        "INSERT INTO \"RTCONTROL\" (\"CTRLSIGNALID\", \"CTRLSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"NODEALIAID\", \"UNITID\", \"UNITMODELID\", \"CLOSEPOINTID\", "
        "\"TRIPPOINTID\", \"STOPPOINTID\", \"CONTROLTYPE\", \"CONDITIONEXPID\", "
        "\"CLOSESEQINNODE\", \"TRIPSEQINNODE\", \"STOPSEQINNODE\", \"NEEDCHECKSTATE\", "
        "\"NEEDWFCHECK\", \"YKALLOWSTOP\") "
        "VALUES (7002, 'PCS1无功标度设定', 1, 1, 1, 1, 100, 10, 1002, 0, 0, 5, 0, 2, 0, 0, 0, 0, 0)",
        "INSERT INTO \"ARPSET\" (\"YSSIGNALID\", \"YSSIGNALNAME\", \"SITEID\", \"BAYID\", "
        "\"EQUIPID\", \"CHANNELTYPE\", \"NODEALIAID\", \"UNITLOGICID\", \"UNITID\", "
        "\"UNITMODELID\", \"CPUADR\", \"SEQINNODE\", \"POINTID\", \"NEEDCHECKVALUE\") "
        "VALUES (7001, 'PCS1有功遥设', 1, 1, 1, 0, 1, 0, 100, 10, 0, 10, 2001, 1)",
        "INSERT INTO \"CFGHOST\" (\"ID\", \"HOSTPORTDESCRIPTION\", \"NODEALIAID\", \"SECTID\", "
        "\"MASTERPORTINSECTID\", \"PROTOCOLID\", \"SLAVESTATIONID\", \"DDNO\", \"ISUSED\", "
        "\"FULLSCALE\") "
        "VALUES (1, '省调104', 1, 1, 2, 104, 1, 1, 1, 32767)",
        "INSERT INTO \"CFGDIAODUSIG\" (\"ID\", \"DDNO\", \"DDSEQID\", \"NODEALIAID\", "
        "\"UNITID\", \"CHANNELID\", \"SIGTYPE\", \"SIGSUBTYPE\", \"YCSCOPE\", \"SCALE\", "
        "\"VALIDFLAG\", \"CHANNELNAME\") "
        "VALUES (1, 1, 6001, 1, 100, 10, 5, 1, 100, 0, 1, '有功遥设')",
        "INSERT INTO \"CFGDIAODUSIG\" (\"ID\", \"DDNO\", \"DDSEQID\", \"NODEALIAID\", "
        "\"UNITID\", \"CHANNELID\", \"SIGTYPE\", \"SIGSUBTYPE\", \"YCSCOPE\", \"SCALE\", "
        "\"VALIDFLAG\", \"CHANNELNAME\") "
        "VALUES (2, 1, 6002, 1, 100, 2, 4, 2, 0, 10.0, 1, '无功标度遥调')"
    };
    for (std::size_t i = 0; i < sizeof(sqls) / sizeof(sqls[0]); ++i) {
        if (!execSql(&db, sqls[i])) {
            return false;
        }
    }
    return true;
}

void sendFrame(QTcpSocket* socket, const QByteArray& bytes)
{
    socket->write(bytes);
    socket->flush();
}

QByteArray buildIFrame(quint16 sendSeq, quint16 recvSeq, const QByteArray& asdu)
{
    QByteArray frame;
    frame.append(static_cast<char>(0x68));
    frame.append(static_cast<char>(4 + asdu.size()));
    frame.append(static_cast<char>((sendSeq << 1) & 0xFF));
    frame.append(static_cast<char>((sendSeq >> 7) & 0xFF));
    frame.append(static_cast<char>((recvSeq << 1) & 0xFF));
    frame.append(static_cast<char>((recvSeq >> 7) & 0xFF));
    frame.append(asdu);
    return frame;
}

QByteArray buildStartDtAct()
{
    static const unsigned char raw[6] = {0x68, 0x04, 0x07, 0x00, 0x00, 0x00};
    return QByteArray(reinterpret_cast<const char*>(raw), 6);
}

QByteArray buildStartDtCon()
{
    static const unsigned char raw[6] = {0x68, 0x04, 0x0B, 0x00, 0x00, 0x00};
    return QByteArray(reinterpret_cast<const char*>(raw), 6);
}

QByteArray buildSetpointAsdu(quint8 typeId, quint16 ca, quint32 ioa, qint16 intVal)
{
    QByteArray asdu;
    asdu.append(static_cast<char>(typeId));
    asdu.append(static_cast<char>(0x01));  // VSQ=1
    asdu.append(static_cast<char>(0x06));  // COT=6 (Act)
    asdu.append(static_cast<char>(0x00));
    asdu.append(static_cast<char>(ca & 0xFF));
    asdu.append(static_cast<char>((ca >> 8) & 0xFF));
    asdu.append(static_cast<char>(ioa & 0xFF));
    asdu.append(static_cast<char>((ioa >> 8) & 0xFF));
    asdu.append(static_cast<char>((ioa >> 16) & 0xFF));
    asdu.append(static_cast<char>(intVal & 0xFF));
    asdu.append(static_cast<char>((intVal >> 8) & 0xFF));
    asdu.append(static_cast<char>(0x00));  // QOS: S/E=0 execute
    return asdu;
}

}  // namespace

int main(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--help") == 0 || std::strcmp(argv[i], "-h") == 0) {
            std::printf("Usage: %s [--help] [--version]\n", kProgramName);
            return 0;
        }
        if (std::strcmp(argv[i], "--version") == 0 || std::strcmp(argv[i], "-v") == 0) {
            std::printf("%s %s\n", kProgramName, kProgramVersion);
            return 0;
        }
    }
    QCoreApplication app(argc, argv);

    QTemporaryDir dir;
    expectTrue(dir.isValid(), "temporary dir created");
    const QString iniPath = dir.filePath(QStringLiteral("db.ini"));
    writeDbIni(iniPath, dir.filePath(QStringLiteral("cfg.sqlite")));
    expectTrue(seedConfigDb(iniPath), "seed sqlite config db");

    // 1. ConfigPortSource 装载验证：ARPSET + RTANALOG.LINKYSID + 同号隔离 + 调度 SIGTYPE=5。
    ConfigPortSource source(iniPath);
    QVector<PortConfig> ports;
    QVector<PortConfig> forwards;
    QString err;
    expectTrue(source.loadChannels(&ports, &forwards, &err), "loadChannels ok");
    expectEq(ports.size(), 1, "1 acquisition port loaded");
    expectEq(forwards.size(), 1, "1 dispatch forward channel loaded");

    const PortConfig& acqCfg = ports.at(0);
    expectEq(acqCfg.ctrlBurst, 6, "RESINFO CTRLBURST=6 parsed");
    expectEq(acqCfg.manualHoldMs, 30000, "RESINFO MANUALHOLDMS=30000 parsed");
    expectEq(acqCfg.defaultSetpointType, arp::scada::control_type::SetpointNormalized,
             "RESINFO SETPOINTTYPE=4 parsed");
    expectEq(acqCfg.controls.size(), 3, "2 RTCONTROL + 1 ARPSET loaded on acq port");

    const ControlBinding* foundCtrl7001 = nullptr;
    const ControlBinding* foundArp7001 = nullptr;
    for (int i = 0; i < acqCfg.controls.size(); ++i) {
        const ControlBinding& cb = acqCfg.controls.at(i);
        if (cb.ctrlSignalId == 7001 && cb.targetKind == arp::rtdb::SetpointTargetControl) {
            foundCtrl7001 = &cb;
        } else if (cb.ctrlSignalId == 7001 && cb.targetKind == arp::rtdb::SetpointTargetArpSet) {
            foundArp7001 = &cb;
        }
    }
    expectTrue(foundCtrl7001 != nullptr && foundArp7001 != nullptr,
               "RTCONTROL:7001 and ARPSET:7001 coexist without collision");
    if (foundArp7001 != nullptr) {
        expectEq(foundArp7001->pointId, 2001, "ARPSET 104 pointId == 2001");
        expectTrue(foundArp7001->needCheckValue, "ARPSET NEEDCHECKVALUE == true");
        expectEq(foundArp7001->linkAnalogId, 3001, "ARPSET joined RTANALOG.LINKYSID == 3001");
        expectNear(foundArp7001->analogScale, 100.0, 1e-9, "ARPSET analogScale == 100.0");
        expectNear(foundArp7001->analogScope, 32768.0, 1e-9, "ARPSET analogScope == 32768.0");
        expectEq(foundArp7001->parallelControlNum, 2, "PARALLELCONTROLNUM == 2");
        expectEq(foundArp7001->parallelSetNum, 4, "PARALLELSETNUM == 4");
    }

    const PortConfig& fwdCfg = forwards.at(0);
    expectEq(fwdCfg.controls.size(), 2, "2 dispatch command targets loaded (1 ARPSET + 1 RTCONTROL)");
    expectEq(fwdCfg.controls.at(0).targetKind, arp::rtdb::SetpointTargetArpSet,
             "SIGTYPE=5 resolved to SetpointTargetArpSet");
    expectNear(fwdCfg.controls.at(0).dispatchFullScale, 100.0, 1e-9,
               "dispatchFullScale == 100.0 from YCSCOPE");
    expectNear(fwdCfg.controls.at(1).dispatchScaleFactor, 10.0, 1e-9,
               "dispatchScaleFactor == 10.0 from SCALE");

    // 2. 调度转发 C_SE_NA_1 (YCSCOPE=100) 与 C_SE_NB_1 (SCALE=10) 工程量换算实测。
    RtdbMng& db = RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 32;
    cap.digitalPoints = 16;
    cap.powerPoints = 8;
    cap.ycQueue = 32;
    cap.yxQueue = 32;
    cap.soeQueue = 32;
    cap.commandQueue = 32;
    cap.controlResultQueue = 32;
    cap.controlDownQueue = 32;
    cap.ackQueue = 16;
    cap.ymQueue = 16;
    cap.manualQueue = 16;
    cap.autoSetpointSlots = 32;
    cap.virtualDownQueue = 16;
    expectEq(db.open(cap), arp::rtdb::kOk, "open rtdb for setpoint e2e");

    Iec104ForwardChannel fwdChannel(fwdCfg, &db);
    expectTrue(fwdChannel.start(&err), "start Iec104ForwardChannel");

    QTcpSocket master;
    master.setProxy(QNetworkProxy::NoProxy);
    master.connectToHost(QHostAddress::LocalHost, fwdChannel.listenPort());
    expectTrue(pumpUntil([&]() { return master.state() == QAbstractSocket::ConnectedState; }, 3000),
               "dispatch master connected");
    sendFrame(&master, buildStartDtAct());
    expectTrue(pumpUntil([&]() { return fwdChannel.linkState() == arp::protocol::LinkStateUp; }, 3000),
               "dispatch STARTDT active");

    // 调度主站下发 C_SE_NA_1 (IOA 6001, 码值 16384 ≈ 50.0% of 32767, 满度 100 MW) -> 应得 ~50.0 MW SetpointFloat!
    sendFrame(&master, buildIFrame(0, 0, buildSetpointAsdu(48, 1, 6001, 16384)));
    // 调度主站下发 C_SE_NB_1 (IOA 6002, 码值 250, SCALE=10) -> 应得 25.0 SetpointFloat!
    sendFrame(&master, buildIFrame(1, 0, buildSetpointAsdu(49, 1, 6002, 250)));

    CommandValue cmd1 = CommandValue::empty();
    CommandValue cmd2 = CommandValue::empty();
    expectTrue(pumpUntil([&]() { return db.commandCount() >= 2; }, 3000),
               "both scaled dispatch setpoints landed in command queue");
    expectTrue(db.popCommand(&cmd1), "pop dispatch C_SE_NA_1 command");
    expectTrue(db.popCommand(&cmd2), "pop dispatch C_SE_NB_1 command");

    expectEq(cmd1.targetKind, arp::rtdb::SetpointTargetArpSet, "cmd1 targetKind == ArpSet");
    expectEq(cmd1.CTRLSIGNALID, 7001, "cmd1 YSSIGNALID == 7001");
    expectEq(cmd1.CONTROLTYPE, arp::scada::control_type::SetpointFloat,
             "cmd1 scaled to engineering SetpointFloat");
    expectNear(cmd1.SETTINGVALUE, 16384.0 / 32767.0 * 100.0, 0.01,
               "cmd1 engineering value == 50.0 MW (not raw 0.5)");

    expectEq(cmd2.targetKind, arp::rtdb::SetpointTargetControl, "cmd2 targetKind == Control");
    expectEq(cmd2.CTRLSIGNALID, 7002, "cmd2 CTRLSIGNALID == 7002");
    expectEq(cmd2.CONTROLTYPE, arp::scada::control_type::SetpointFloat,
             "cmd2 scaled to engineering SetpointFloat");
    expectNear(cmd2.SETTINGVALUE, 25.0, 1e-6, "cmd2 engineering value == 25.0");

    // 3. 下行采集 Iec104PortChannel 验证 ARPSET 反工程量编码（50.0 MW -> C_SE_NA_1 码值 16384）与 targetKind 回执。
    MemoryByteTransport acqClient;
    MemoryByteTransport acqPeer;
    MemoryByteTransport::pair(&acqClient, &acqPeer);

    int seenTypeId = 0;
    quint32 seenIoa = 0;
    qint16 seenNva = 0;
    quint16 peerSendSeq = 0;
    QObject::connect(&acqPeer, &MemoryByteTransport::bytesReceived, &acqPeer,
                     [&](const QByteArray& bytes) {
                         if (bytes.size() == 6 && static_cast<quint8>(bytes.at(2)) == 0x07) {
                             acqPeer.write(buildStartDtCon());
                             return;
                         }
                         if (bytes.size() >= 18 && static_cast<quint8>(bytes.at(0)) == 0x68
                             && (static_cast<quint8>(bytes.at(2)) & 0x01) == 0) {
                             const quint8 typeId = static_cast<quint8>(bytes.at(6));
                             if (typeId == 48) {  // C_SE_NA_1
                                 seenTypeId = typeId;
                                 seenIoa = static_cast<quint8>(bytes.at(12))
                                           | (static_cast<quint32>(static_cast<quint8>(bytes.at(13))) << 8)
                                           | (static_cast<quint32>(static_cast<quint8>(bytes.at(14))) << 16);
                                 const quint16 u16 =
                                     static_cast<quint16>(static_cast<quint8>(bytes.at(15))
                                                          | (static_cast<quint16>(
                                                                 static_cast<quint8>(bytes.at(16)))
                                                             << 8));
                                 seenNva = static_cast<qint16>(u16);
                                 // 回送 ACTCON+ (COT=7)。
                                 QByteArray confirmAsdu = bytes.mid(6);
                                 confirmAsdu[2] = static_cast<char>(0x07);
                                 const quint16 peerRecv = static_cast<quint16>(
                                     (((static_cast<quint8>(bytes.at(2))
                                        | (static_cast<quint16>(static_cast<quint8>(bytes.at(3)))
                                           << 8))
                                       >> 1)
                                      + 1)
                                     & 0x7FFF);
                                 acqPeer.write(buildIFrame(peerSendSeq++, peerRecv, confirmAsdu));
                             }
                         }
                     });

    RtdbSink sink(&db);
    Iec104PortChannel acqChannel(acqCfg, &sink);
    acqChannel.setTransports(&acqClient, nullptr);
    expectTrue(acqChannel.start(&err), "start Iec104PortChannel");
    acqClient.open();
    acqPeer.open();
    expectTrue(pumpUntil([&]() { return acqChannel.linkState() == arp::protocol::LinkStateUp; }, 3000),
               "acq 104 link up");

    ControlDispatcher dispatcher(&db);
    dispatcher.addChannel(&acqChannel);
    dispatcher.start();

    CommandValue downCmd = CommandValue::empty();
    downCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
    downCmd.CTRLSIGNALID = 7001;
    downCmd.CONTROLTYPE = arp::scada::control_type::SetpointFloat;
    downCmd.OPERTYPE = arp::scada::oper_type::Close;
    downCmd.SETTINGVALUE = 50.0;  // 50.0 MW -> 50 * 32768 / 100 = 16384
    downCmd.controlStep = arp::scada::control_phase::Idle;
    expectEq(db.writeControlDown(downCmd), arp::rtdb::kOk, "write ARPSET down cmd");

    ControlResult res = ControlResult::empty();
    const bool gotRes = pumpUntil([&]() { return db.popControlResult(&res); }, 3000);
    expectTrue(gotRes, "ARPSET control result returned");
    expectEq(seenTypeId, 48, "downstream wire ASDU is C_SE_NA_1 (SETPOINTTYPE=4)");
    expectEq(static_cast<long long>(seenIoa), 2001, "downstream wire IOA == 2001");
    expectEq(seenNva, 16384, "downstream wire NVA == 16384 (reverseControlEngineering)");
    expectEq(res.targetKind, arp::rtdb::SetpointTargetArpSet, "ControlResult preserves targetKind");
    expectEq(res.CTRLSIGNALID, 7001, "ControlResult id == 7001");
    expectEq(res.resultCode, arp::scada::control_result::Success, "ControlResult == Success");

    dispatcher.stop();
    acqChannel.stop(false);
    master.abort();
    fwdChannel.stop();
    db.close();

    if (g_failed != 0) {
        std::fprintf(stderr, "%s: %d of %d checks failed\n", kProgramName, g_failed, g_checks);
        return 1;
    }
    std::printf("%s: all %d checks passed\n", kProgramName, g_checks);
    return 0;
}
