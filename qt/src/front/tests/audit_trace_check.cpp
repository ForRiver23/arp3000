// arp_front_audit_trace_check：控制全链路溯源与原始报文不可变审计落盘（B1.5）自检。
// 覆盖：
//   1. ControlAuditLog 按日 JSONL 落盘、UTF-8 无 BOM / LF、大文件编号轮换与 readRecent 往返；
//   2. 调度 IEC 104 主站下发 C_SE_NC_1（带 OA=7）→ Iec104ForwardChannel 填充 CommandValue.peerEndpoint
//      （ip:port OA=7）与 rawFrame（完整 ASDU），落盘 dispatch_rx，并经 FrontMonitor 推给订阅方；
//   3. ScadaRuntime::directExecute 生成 HTOPERATIONLOG.ORIGSTATION（含 IP:Port 与 OA）及
//      OPERATIONMSG（含 req= 与 RX= 原始帧十六进制且不超过 300 字节），同时保持空端点时的向后兼容；
//   4. 调度白名单拒绝非授权 IP 连接并落盘 dispatch_reject_peer；
//   5. 采集口 ModbusTcpPortChannel 在零报文监视订阅方（无 FrontMonitor）时执行 Lane M 与 Lane A 控制：
//      强制落盘 device_tx / device_rx 原始控制报文，且回写 ControlResult.peerEndpoint / txFrame / rxFrame。

#include "arp/core/text.h"
#include "arp/front/control_audit_log.h"
#include "arp/front/front_monitor.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/modbus_tcp_port_channel.h"
#include "arp/front/rtdb_sink.h"
#include "arp/proto_debug/monitor_channel.h"
#include "arp/proto_debug/monitor_subscriber.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/scada/runtime.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QFile>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace {

using arp::front::ControlAuditLog;
using arp::front::ControlAuditRecord;
using arp::front::ControlBinding;
using arp::front::FrontMonitor;
using arp::front::Iec104ForwardChannel;
using arp::front::ModbusTcpPortChannel;
using arp::front::PortConfig;
using arp::front::PortKind;
using arp::front::RtdbSink;
using arp::rtdb::AutoSetpointRequest;
using arp::rtdb::AutoSetpointResponse;
using arp::rtdb::CommandValue;
using arp::rtdb::ControlResult;
using arp::rtdb::RtdbMng;

const char kProgramName[] = "arp_front_audit_trace_check";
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

QByteArray buildStartDtAct()
{
    const unsigned char raw[6] = {0x68, 0x04, 0x07, 0x00, 0x00, 0x00};
    return QByteArray(reinterpret_cast<const char*>(raw), 6);
}

QByteArray buildIFrame(quint16 sendSeq, quint16 recvSeq, const QByteArray& asdu)
{
    QByteArray frame;
    frame.append(static_cast<char>(0x68));
    frame.append(static_cast<char>(4 + asdu.size()));
    const quint16 ns = static_cast<quint16>(sendSeq << 1);
    const quint16 nr = static_cast<quint16>(recvSeq << 1);
    frame.append(static_cast<char>(ns & 0xFF));
    frame.append(static_cast<char>((ns >> 8) & 0xFF));
    frame.append(static_cast<char>(nr & 0xFF));
    frame.append(static_cast<char>((nr >> 8) & 0xFF));
    frame.append(asdu);
    return frame;
}

// 构造 C_SE_NC_1（Type 50 短浮点设定值），携带显式源发地址 OA 与信息体地址 IOA。
QByteArray buildShortFloatSetpointAsdu(quint8 originator, quint16 ca, quint32 ioa, float value)
{
    QByteArray asdu;
    asdu.append(static_cast<char>(50));          // C_SE_NC_1
    asdu.append(static_cast<char>(1));           // VSQ = 1
    asdu.append(static_cast<char>(6));           // COT = ACT(6)
    asdu.append(static_cast<char>(originator));  // OA
    asdu.append(static_cast<char>(ca & 0xFF));
    asdu.append(static_cast<char>((ca >> 8) & 0xFF));
    asdu.append(static_cast<char>(ioa & 0xFF));
    asdu.append(static_cast<char>((ioa >> 8) & 0xFF));
    asdu.append(static_cast<char>((ioa >> 16) & 0xFF));
    char fbytes[4];
    std::memcpy(fbytes, &value, 4);
    asdu.append(fbytes, 4);
    asdu.append(static_cast<char>(0x00));  // QOS = execute (S/E=0)
    return asdu;
}

void sendFrame(QTcpSocket* sock, const QByteArray& bytes)
{
    sock->write(bytes);
    sock->flush();
}

// 最小 Modbus TCP 仿真从站：原样回显 FC06 写单寄存器应答。
class EchoModbusServer : public QObject {
public:
    explicit EchoModbusServer(QObject* parent = nullptr)
        : QObject(parent)
        , m_server(this)
        , m_requests(0)
        , m_lastWrittenValue(0)
    {
        m_server.setProxy(QNetworkProxy::NoProxy);
        connect(&m_server, &QTcpServer::newConnection, this, [this]() {
            while (m_server.hasPendingConnections()) {
                QTcpSocket* sock = m_server.nextPendingConnection();
                connect(sock, &QTcpSocket::readyRead, this, [this, sock]() {
                    const QByteArray rx = sock->readAll();
                    if (rx.size() >= 12 && static_cast<unsigned char>(rx.at(7)) == 0x06u) {
                        m_requests += 1;
                        m_lastWrittenValue =
                            (static_cast<quint16>(static_cast<unsigned char>(rx.at(10))) << 8)
                            | static_cast<quint16>(static_cast<unsigned char>(rx.at(11)));
                        sock->write(rx.left(12));
                        sock->flush();
                    }
                });
                connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
            }
        });
    }

    bool listen() { return m_server.listen(QHostAddress::LocalHost, 0); }
    quint16 port() const { return m_server.serverPort(); }
    int requests() const { return m_requests; }
    quint16 lastWrittenValue() const { return m_lastWrittenValue; }

private:
    QTcpServer m_server;
    int m_requests;
    quint16 m_lastWrittenValue;
};

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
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

    // 1. ControlAuditLog 写入、编码规范与轮换自检。
    QTemporaryDir rotDir;
    expectTrue(rotDir.isValid(), "audit rotation temp dir created");
    {
        ControlAuditLog rotLog(rotDir.path());
        rotLog.setMaxFileBytes(1024);
        for (int i = 0; i < 6; ++i) {
            ControlAuditRecord rec;
            rec.utcMs = 1796198400000LL + i * 1000;
            rec.monoMs = 1000 + i * 100;
            rec.event = QStringLiteral("device_tx");
            rec.lane = QStringLiteral("M");
            rec.portId = 101;
            rec.requestId = 9000 + i;
            rec.signalId = 5001;
            rec.peerEndpoint = QStringLiteral("127.0.0.1:5020");
            rec.rawFrame = QByteArrayLiteral("\x00\x01\x00\x00\x00\x06\x01\x06\x00\x0A\x04\xD2");
            expectTrue(rotLog.record(rec), "audit rotation write succeeded");
        }
        const QStringList files = QDir(rotDir.path()).entryList(
            QStringList() << QStringLiteral("control_audit_*.jsonl"), QDir::Files);
        expectTrue(files.size() >= 2, "audit log rotated into multiple files");
        const QVector<ControlAuditRecord> recent = ControlAuditLog::readRecent(rotDir.path(), 10);
        expectEq(recent.size(), 6, "audit readRecent recovered all 6 records across rotated files");
        if (recent.size() == 6) {
            expectEq(recent.at(0).requestId, 9000, "audit record order oldest first");
            expectEq(recent.at(5).requestId, 9005, "audit record order newest last");
            expectTrue(recent.at(5).rawFrame
                           == QByteArrayLiteral("\x00\x01\x00\x00\x00\x06\x01\x06\x00\x0A\x04\xD2"),
                       "audit rawFrame hex round-trip exact");
        }
        QFile f(rotDir.filePath(files.first()));
        if (f.open(QIODevice::ReadOnly)) {
            const QByteArray raw = f.readAll();
            expectTrue(!raw.startsWith("\xEF\xBB\xBF"), "audit jsonl has no UTF-8 BOM");
            expectTrue(!raw.contains('\r'), "audit jsonl uses LF line endings");
        }
    }

    // 2. 初始化进程内实时库（布局 19）。
    RtdbMng& db = RtdbMng::instance();
    arp::rtdb::Capacity cap;
    cap.analogPoints = 16;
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
    cap.autoSetpointSlots = 16;
    cap.virtualDownQueue = 16;
    expectEq(db.open(cap), arp::rtdb::kOk, "open in-process rtdb layout 19");

    QTemporaryDir auditDir;
    expectTrue(auditDir.isValid(), "e2e audit temp dir created");
    ControlAuditLog auditLog(auditDir.path());

    // 3. 调度转发全链路溯源 + FrontMonitor 附带 peerEndpoint + ScadaRuntime ORIGSTATION/OPERATIONMSG。
    PortConfig fwdCfg;
    fwdCfg.kind = PortKind::Iec104;
    fwdCfg.port.PORTID = 801;
    fwdCfg.port.PORTTYPE = 6;
    fwdCfg.port.PORTPROTOCOLID = 104;
    fwdCfg.port.IFOPENED = 1;
    fwdCfg.port.net.PARANETPORT = 0;
    fwdCfg.hostId = 11;
    fwdCfg.channelName = QStringLiteral("省调专线");
    fwdCfg.commonAddress = 1;
    ControlBinding fwdCtrl;
    fwdCtrl.ctrlSignalId = 7001;
    fwdCtrl.targetKind = arp::rtdb::SetpointTargetArpSet;
    fwdCtrl.pointId = 101;
    fwdCfg.controls.append(fwdCtrl);

    Iec104ForwardChannel fwdChannel(fwdCfg, &db);
    fwdChannel.setAuditLog(&auditLog);
    QString err;
    expectTrue(fwdChannel.start(&err), "start dispatch forward channel");

    // 挂接报文监视并订阅，核对 DebugRecord.peerEndpoint 带出调度主站 IP:Port。
    std::random_device rd;
    const QString monName = arp::proto_debug::monitorChannelName(
        QStringLiteral("audit_%1_%2")
            .arg(static_cast<qulonglong>(QCoreApplication::applicationPid()))
            .arg(static_cast<quint32>(rd())));
    FrontMonitor monitor;
    expectTrue(monitor.listen(monName, &err), "FrontMonitor listen ok");
    monitor.watch(&fwdChannel);

    arp::proto_debug::MonitorSubscriber sub;
    QVector<arp::proto_debug::DebugRecord> monRecords;
    QObject::connect(&sub, &arp::proto_debug::MonitorSubscriber::recordsReceived,
                     [&](const QVector<arp::proto_debug::DebugRecord>& batch) {
                         monRecords += batch;
                     });
    sub.start(monName);
    expectTrue(pumpUntil([&]() { return sub.isConnected(); }, 3000),
               "MonitorSubscriber connected");

    QTcpSocket master;
    master.setProxy(QNetworkProxy::NoProxy);
    master.connectToHost(QHostAddress::LocalHost, fwdChannel.listenPort());
    expectTrue(pumpUntil([&]() { return master.state() == QAbstractSocket::ConnectedState; }, 3000),
               "dispatch master connected");
    const QString expectedMasterEp =
        QStringLiteral("127.0.0.1:%1").arg(master.localPort());

    sendFrame(&master, buildStartDtAct());
    expectTrue(pumpUntil([&]() { return fwdChannel.linkState() == arp::protocol::LinkStateUp; }, 3000),
               "dispatch STARTDT active");

    const QByteArray expectedAsdu = buildShortFloatSetpointAsdu(7, 1, 101, 88.5f);
    sendFrame(&master, buildIFrame(0, 0, expectedAsdu));

    CommandValue cmd = CommandValue::empty();
    expectTrue(pumpUntil([&]() { return db.commandCount() >= 1; }, 3000),
               "dispatch setpoint arrived in command queue");
    expectTrue(db.popCommand(&cmd), "pop dispatch setpoint");

    const QString cmdPeer = QString::fromUtf8(
        arp::rtdb::utf8Field(cmd.peerEndpoint, sizeof(cmd.peerEndpoint)).c_str());
    const QByteArray cmdRaw(reinterpret_cast<const char*>(cmd.rawFrame),
                            static_cast<int>(cmd.rawFrameLen));
    expectTrue(cmdPeer == expectedMasterEp + QStringLiteral(" OA=7"),
               "CommandValue.peerEndpoint carries normalized IP:Port + OA=7");
    expectTrue(cmdRaw == expectedAsdu, "CommandValue.rawFrame matches exact IEC 104 ASDU bytes");

    // 核对 ScadaRuntime::directExecute 写出 HTOPERATIONLOG.ORIGSTATION 与 OPERATIONMSG。
    arp::scada::ScadaRuntime runtime;
    arp::scada::ArpSet sp;
    sp.YSSIGNALID = 7001;
    sp.YSSIGNALNAME = QStringLiteral("全站有功目标");
    runtime.setSetpoint(sp);

    arp::scada::ControlCommand scadaCmd;
    scadaCmd.CTRLSIGNALID = cmd.CTRLSIGNALID;
    scadaCmd.targetKind = cmd.targetKind;
    scadaCmd.CONTROLTYPE = cmd.CONTROLTYPE;
    scadaCmd.OPERTYPE = cmd.OPERTYPE;
    scadaCmd.hasOperValue = true;
    scadaCmd.OPERVALUE = cmd.SETTINGVALUE;
    scadaCmd.conditionPassed = true;
    scadaCmd.operatorChecked = true;
    scadaCmd.supervisorChecked = true;
    scadaCmd.requestId = cmd.requestId;
    scadaCmd.source = cmd.source;
    scadaCmd.sourceChannel = cmd.sourceChannel;
    scadaCmd.sourceName = QString::fromUtf8(
        arp::rtdb::utf8Field(cmd.sourceName, sizeof(cmd.sourceName)).c_str());
    scadaCmd.peerEndpoint = cmdPeer;
    scadaCmd.rawFrame = cmdRaw;
    const arp::scada::HtOperationLog log = runtime.directExecute(scadaCmd);
    expectTrue(log.ok, "ScadaRuntime directExecute accepted dispatch setpoint");
    expectTrue(log.ORIGSTATION
                   == QStringLiteral("调度：省调专线 [%1 OA=7]").arg(expectedMasterEp),
               "HTOPERATIONLOG.ORIGSTATION carries channel + master IP:Port + OA");
    const QString expectedHex = QString::fromLatin1(expectedAsdu.toHex().toUpper());
    expectTrue(log.OPERATIONMSG.contains(QStringLiteral("req=%1").arg(cmd.requestId))
                   && log.OPERATIONMSG.contains(QStringLiteral("RX=%1").arg(expectedHex)),
               "HTOPERATIONLOG.OPERATIONMSG carries reqId and raw RX ASDU hex");
    expectTrue(log.OPERATIONMSG.toUtf8().size() <= 300,
               "HTOPERATIONLOG.OPERATIONMSG respects VARCHAR2(300)");

    // 核对 MonitorSubscriber 收到带对端 IP:Port 的报文记录。
    expectTrue(pumpUntil([&]() {
                   for (int i = 0; i < monRecords.size(); ++i) {
                       if (monRecords.at(i).peerEndpoint == expectedMasterEp) {
                           return true;
                       }
                   }
                   return false;
               },
               3000),
               "FrontMonitor published DebugRecord with master IP:Port");

    sub.stop();
    master.abort();
    fwdChannel.stop();

    // 4. 调度白名单拒绝非授权 IP 连接并写入 dispatch_reject_peer。
    PortConfig denyCfg = fwdCfg;
    denyCfg.hostId = 12;
    denyCfg.allowedMasterIps = QStringList() << QStringLiteral("10.255.255.1");
    Iec104ForwardChannel denyChannel(denyCfg, &db);
    denyChannel.setAuditLog(&auditLog);
    expectTrue(denyChannel.start(&err), "start whitelist-restricted forward channel");
    QTcpSocket rogue;
    rogue.setProxy(QNetworkProxy::NoProxy);
    rogue.connectToHost(QHostAddress::LocalHost, denyChannel.listenPort());
    expectTrue(pumpUntil([&]() {
                   const QVector<ControlAuditRecord> recs =
                       ControlAuditLog::readRecent(auditDir.path(), 50);
                   for (int i = 0; i < recs.size(); ++i) {
                       if (recs.at(i).event == QStringLiteral("dispatch_reject_peer")
                           && recs.at(i).peerEndpoint.startsWith(QStringLiteral("127.0.0.1:"))) {
                           return true;
                       }
                   }
                   return false;
               },
               3000),
               "whitelist rejection audited with peer IP:Port");
    rogue.abort();
    denyChannel.stop();

    // 5. 采集口 ModbusTcpPortChannel（零 FrontMonitor 订阅方）：Lane M + Lane A 均落盘且回写原始帧。
    EchoModbusServer modbusServer;
    expectTrue(modbusServer.listen(), "EchoModbusServer listening");
    const QString expectedDeviceEp = QStringLiteral("127.0.0.1:%1").arg(modbusServer.port());

    PortConfig mbCfg;
    mbCfg.kind = PortKind::ModbusTcp;
    mbCfg.port.PORTID = 901;
    mbCfg.port.PORTTYPE = 6;
    mbCfg.port.PORTPROTOCOLID = 200;
    mbCfg.port.IFOPENED = 1;
    mbCfg.port.net.PARANETADDR = QStringLiteral("127.0.0.1");
    mbCfg.port.net.PARANETPORT = static_cast<int>(modbusServer.port());
    mbCfg.slaveAddress = 1;
    ControlBinding mbCtrl;
    mbCtrl.ctrlSignalId = 8001;
    mbCtrl.targetKind = arp::rtdb::SetpointTargetArpSet;
    mbCtrl.deviceAddress = 1;
    mbCtrl.pointId = 10;
    mbCtrl.controlType = arp::scada::control_type::SetpointScaled;
    mbCtrl.modbusKind = arp::front::ModbusControlKind::Legacy;
    mbCfg.controls.append(mbCtrl);
    ControlBinding mbAutoCtrl = mbCtrl;
    mbAutoCtrl.ctrlSignalId = 8002;
    mbAutoCtrl.pointId = 11;
    mbCfg.controls.append(mbAutoCtrl);

    RtdbSink sink(&db);
    ModbusTcpPortChannel mbChannel(mbCfg, &sink);
    mbChannel.setAuditLog(&auditLog);
    // 故意不挂任何 FrontMonitor，验证控制取证与监视订阅完全解耦！
    expectTrue(mbChannel.start(&err), "start ModbusTcpPortChannel without monitor");
    expectTrue(pumpUntil([&]() { return mbChannel.netSideState(arp::protocol::NetSideA) == 1; },
                         3000),
               "ModbusTcpPortChannel TCP connected");

    // 5a. Lane M 命令
    CommandValue mbCmd = CommandValue::empty();
    mbCmd.CTRLSIGNALID = 8001;
    mbCmd.targetKind = arp::rtdb::SetpointTargetArpSet;
    mbCmd.CONTROLTYPE = arp::scada::control_type::SetpointScaled;
    mbCmd.OPERTYPE = arp::scada::oper_type::Close;
    mbCmd.SETTINGVALUE = 1234.0;
    mbCmd.controlStep = arp::scada::control_phase::Executing;
    mbCmd.requestId = 424242;
    arp::rtdb::copyUtf8Field("HMI-TEST", mbCmd.sourceName, sizeof(mbCmd.sourceName));
    expectTrue(mbChannel.handleCommand(mbCtrl, mbCmd), "Modbus Lane M handleCommand accepted");

    ControlResult mbRes = ControlResult();
    expectTrue(pumpUntil([&]() { return db.popControlResult(&mbRes); }, 3000),
               "Modbus Lane M ControlResult received");
    expectEq(mbRes.resultCode, arp::scada::control_result::Success,
             "Modbus Lane M ControlResult success");
    expectEq(modbusServer.lastWrittenValue(), 1234, "Modbus server received register value 1234");
    const QString resPeer = QString::fromUtf8(
        arp::rtdb::utf8Field(mbRes.peerEndpoint, sizeof(mbRes.peerEndpoint)).c_str());
    expectTrue(resPeer == expectedDeviceEp,
               "ControlResult.peerEndpoint matches Modbus device IP:Port");
    expectTrue(mbRes.txFrameLen >= 12 && mbRes.rxFrameLen >= 12,
               "ControlResult carries raw Modbus TX and RX frames");
    if (mbRes.txFrameLen >= 12 && mbRes.rxFrameLen >= 12) {
        expectEq(mbRes.txFrame[7], 0x06, "ControlResult.txFrame has FC06");
        expectEq(mbRes.txFrame[10], 0x04, "ControlResult.txFrame high byte 0x04 (1234)");
        expectEq(mbRes.txFrame[11], 0xD2, "ControlResult.txFrame low byte 0xD2 (1234)");
        expectTrue(std::memcmp(mbRes.txFrame, mbRes.rxFrame, 12) == 0,
                   "ControlResult.rxFrame matches echoed FC06 response");
    }

    // 5b. Lane A 自动遥调邮箱命令（使用另一目标点 8002，避免与 8001 的人工让权窗撞车）
    AutoSetpointRequest autoReq = AutoSetpointRequest::empty();
    autoReq.targetKind = arp::rtdb::SetpointTargetArpSet;
    autoReq.targetId = 8002;
    autoReq.CONTROLTYPE = arp::scada::control_type::SetpointScaled;
    autoReq.value = 2345.0;
    autoReq.issuerEpoch = static_cast<std::uint32_t>(db.roleEpoch());
    autoReq.priority = arp::rtdb::AutoPriorityNormal;
    autoReq.validUntilMonoMs = static_cast<std::int64_t>(RtdbMng::monotonicNowMs()) + 5000;
    std::vector<AutoSetpointRequest> autoReqs;
    autoReqs.push_back(autoReq);
    expectEq(db.writeAutoSetpoints(&autoReqs), 1, "writeAutoSetpoints wrote 1 slot");
    const std::uint64_t writtenSeq = autoReqs[0].reqSeq;
    expectTrue(writtenSeq >= 1, "writeAutoSetpoints assigned reqSeq >= 1");
    const int slot = db.findAutoSetpointSlot(arp::rtdb::SetpointTargetArpSet, 8002);
    expectTrue(slot >= 0, "found auto setpoint mailbox slot");
    expectTrue(mbChannel.offerAutoSetpoint(slot, mbAutoCtrl, autoReqs[0], autoReqs[0].issuerEpoch),
               "Modbus Lane A offerAutoSetpoint accepted");
    AutoSetpointResponse autoResp = AutoSetpointResponse::empty();
    expectTrue(pumpUntil([&]() {
                   return db.readAutoSetpoint(arp::rtdb::SetpointTargetArpSet, 8002, nullptr,
                                              &autoResp)
                          && autoResp.ackReqSeq == writtenSeq;
               },
               3000),
               "Modbus Lane A mailbox ack received");
    expectEq(autoResp.state, arp::rtdb::AutoDone, "Modbus Lane A state == AutoDone");
    expectEq(modbusServer.lastWrittenValue(), 2345, "Modbus server received Lane A value 2345");

    mbChannel.stop();

    // 6. 核对不可变审计落盘文件包含完整 5 类记录：dispatch_rx、dispatch_reject_peer、
    //    Lane M device_tx/device_rx、Lane A device_tx/device_rx。
    const QVector<ControlAuditRecord> allAudit = ControlAuditLog::readRecent(auditDir.path(), 100);
    bool hasDispatchRx = false;
    bool hasRejectPeer = false;
    bool hasManualTx = false;
    bool hasManualRx = false;
    bool hasAutoTx = false;
    bool hasAutoRx = false;
    for (int i = 0; i < allAudit.size(); ++i) {
        const ControlAuditRecord& r = allAudit.at(i);
        if (r.event == QStringLiteral("dispatch_rx") && r.originator == 7
            && r.peerEndpoint == expectedMasterEp && r.rawFrame == expectedAsdu) {
            hasDispatchRx = true;
        } else if (r.event == QStringLiteral("dispatch_reject_peer")) {
            hasRejectPeer = true;
        } else if (r.event == QStringLiteral("device_tx") && r.lane == QStringLiteral("M")
                   && r.requestId == 424242 && r.peerEndpoint == expectedDeviceEp
                   && r.rawFrame.size() >= 12) {
            hasManualTx = true;
        } else if (r.event == QStringLiteral("device_rx") && r.lane == QStringLiteral("M")
                   && r.requestId == 424242 && r.resultCode == arp::scada::control_result::Success
                   && r.rawFrame.size() >= 12) {
            hasManualRx = true;
        } else if (r.event == QStringLiteral("device_tx") && r.lane == QStringLiteral("A")
                   && r.autoReqSeq == writtenSeq && r.peerEndpoint == expectedDeviceEp
                   && r.rawFrame.size() >= 12) {
            hasAutoTx = true;
        } else if (r.event == QStringLiteral("device_rx") && r.lane == QStringLiteral("A")
                   && r.autoReqSeq == writtenSeq && r.resultCode == arp::scada::control_result::Success
                   && r.rawFrame.size() >= 12) {
            hasAutoRx = true;
        }
    }
    expectTrue(hasDispatchRx, "audit JSONL contains dispatch_rx with IP:Port, OA=7, exact ASDU");
    expectTrue(hasRejectPeer, "audit JSONL contains dispatch_reject_peer");
    expectTrue(hasManualTx, "audit JSONL contains Lane M device_tx without monitor subscriber");
    expectTrue(hasManualRx, "audit JSONL contains Lane M device_rx without monitor subscriber");
    expectTrue(hasAutoTx, "audit JSONL contains Lane A device_tx with writtenSeq");
    expectTrue(hasAutoRx, "audit JSONL contains Lane A device_rx with writtenSeq");

    db.close();
    std::printf("%s: %d checks, %d failed\n", kProgramName, g_checks, g_failed);
    return g_failed == 0 ? 0 : 1;
}
