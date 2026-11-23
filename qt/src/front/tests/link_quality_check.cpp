// arp_front_link_quality_check：通讯中断与异常应答时点的品质。
// 1. Modbus RTU（内存传输对仿真 RTU 对端）：
//    - 对端对读保持寄存器回异常应答（功能码 83）：该遥测置无效（IV）、值保持，遥信不受影响；恢复后回到有效；
//    - 对端静默到重试耗尽：端口下的遥测、遥信都置无效、值保持；对端恢复后回到有效；
//    - 对端延迟应答时下发写寄存器：写命令不被拒绝，等读应答收完、再过 3.5 个字符的静默才发出。
// 2. IEC 104（本机回环 TCP 对仿真子站）：子站断开后端口下的点置无效、值保持。
// 3. 端口启动与停止：断面上留着上次的有效值、子站不在时，端口一启动这些点就置无效（值保持），
//    不把旧值当现场值；子站在、值已有效时，端口停止后点置无效。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"
#include "arp/front/testing/peer_server.h"

#include "arp/core/text.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/modbus_types.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "sim_peer.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QTimer>

#include <functional>

namespace {

const char kCheckName[] = "arp_front_link_quality_check";
const qint64 kAnalogSignal = 5101;
const qint64 kDigitalSignal = 4101;
const qint64 kIecDigitalSignal = 6001;
const qint64 kIecAnalogSignal = 6002;
const qint64 kControlSignal = 7101;
const qint64 kLeftDigitalSignal = 6011;
const qint64 kLeftAnalogSignal = 6012;
const int kControlRegister = 7;
const qint64 kInvalid = 0x80;
const int kWaitMs = 5000;
// 9600 波特时 3.5 个字符约 4 毫秒；内存传输按事件循环投递，留 1 毫秒余量。
const qint64 kMinSilenceMs = 3;
const int kReplyDelayMs = 40;

// 没有 scada 取队列：自检替它取走，队列满了写入会被整笔拒绝。
void drainQueues()
{
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::AnalogValue analog;
    while (db.popYc(&analog)) {
    }
    arp::rtdb::DigitalValue digital;
    while (db.popYx(&digital)) {
    }
    arp::rtdb::ControlResult result;
    while (db.popControlResult(&result)) {
    }
}

bool pumpUntil(const std::function<bool()>& done, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        drainQueues();
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    return true;
}

bool fail(const QString& step)
{
    arp::front::writeErrorLine(kCheckName, step);
    return false;
}

bool analogIs(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    return arp::rtdb::RtdbMng::instance().readYc(signalId, &analog) && analog.REALVALUE == value
           && analog.STATUS == status;
}

bool digitalIs(qint64 signalId, double value, qint64 status)
{
    arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
    return arp::rtdb::RtdbMng::instance().readYx(signalId, &digital) && digital.REALVALUE == value
           && digital.STATUS == status;
}

quint16 crc16(const QByteArray& bytes)
{
    quint16 crc = 0xFFFF;
    for (int i = 0; i < bytes.size(); ++i) {
        crc = static_cast<quint16>(crc ^ static_cast<quint8>(bytes.at(i)));
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc & 1) != 0 ? static_cast<quint16>((crc >> 1) ^ 0xA001) : static_cast<quint16>(crc >> 1);
        }
    }
    return crc;
}

// 仿真 RTU 对端外加几种行为：异常应答、静默、延迟应答；记下写请求到达时离上一次应答过了多久。
class RtuPeer {
public:
    enum class Mode { Normal, HoldingException, Silent, Delayed };

    RtuPeer(arp::front::MemoryByteTransport* side)
        : m_side(side), m_sim(1), m_mode(Mode::Normal), m_clock(), m_lastReplyMs(-1), m_replyPending(false),
          m_writeGapMs(-1), m_writeOverlapped(false), m_readSeen(false)
    {
        m_sim.setHolding(0, 100);
        m_sim.setDiscrete(19, 1);
        m_clock.start();
    }

    void setMode(Mode mode) { m_mode = mode; }
    qint64 writeGapMs() const { return m_writeGapMs; }
    bool writeOverlapped() const { return m_writeOverlapped; }
    bool readSeen() const { return m_readSeen; }
    void clearReadSeen() { m_readSeen = false; }

    void onRequest(const QByteArray& bytes)
    {
        const quint8 function = bytes.size() > 1 ? static_cast<quint8>(bytes.at(1)) : 0;
        if (function == 6) {
            m_writeOverlapped = m_writeOverlapped || m_replyPending;
            m_writeGapMs = m_lastReplyMs < 0 ? -1 : m_clock.elapsed() - m_lastReplyMs;
        } else {
            m_readSeen = true;
        }
        if (m_mode == Mode::Silent) {
            return;
        }
        if (m_mode == Mode::HoldingException && function == 3) {
            QByteArray reply;
            reply.append(static_cast<char>(1)).append(static_cast<char>(0x83)).append(static_cast<char>(2));
            const quint16 crc = crc16(reply);
            reply.append(static_cast<char>(crc & 0xFF)).append(static_cast<char>(crc >> 8));
            send(reply);
            return;
        }
        QByteArray reply;
        m_sim.replyRtu(bytes, &reply);
        if (reply.isEmpty()) {
            return;
        }
        if (m_mode == Mode::Delayed && function != 6) {
            m_replyPending = true;
            QTimer::singleShot(kReplyDelayMs, [this, reply]() {
                m_replyPending = false;
                send(reply);
            });
            return;
        }
        send(reply);
    }

private:
    void send(const QByteArray& reply)
    {
        m_side->write(reply);
        m_lastReplyMs = m_clock.elapsed();
    }

    arp::front::MemoryByteTransport* m_side;
    arp::protocol::test::ModbusSimPeer m_sim;
    Mode m_mode;
    QElapsedTimer m_clock;
    qint64 m_lastReplyMs;
    bool m_replyPending;
    qint64 m_writeGapMs;
    bool m_writeOverlapped;
    bool m_readSeen;
};

arp::front::PortConfig rtuConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdModbusRtu);
    config.port.PORTTYPE = 1;
    config.port.POLLINGINTV = 20;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = 1;
    config.deviceName = QStringLiteral("synthetic-serial");
    config.kind = arp::front::PortKind::ModbusRtu;
    config.slaveAddress = 1;
    config.timeout.ackTimeoutMs = 200;
    config.timeout.retryLimit = 1;
    config.controlTimeoutMs = 2000;
    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = 0;
    analog.signalId = kAnalogSignal;
    config.points.append(analog);
    arp::front::PointBinding digital;
    digital.role = arp::protocol::RoleDigital;
    digital.pointId = 19;
    digital.signalId = kDigitalSignal;
    config.points.append(digital);
    arp::front::ControlBinding control;
    control.ctrlSignalId = kControlSignal;
    control.pointId = kControlRegister;
    config.controls.append(control);
    return config;
}

bool checkException(RtuPeer* peer)
{
    peer->setMode(RtuPeer::Mode::HoldingException);
    if (!pumpUntil([]() { return analogIs(kAnalogSignal, 100.0, kInvalid); }, kWaitMs)
        || !digitalIs(kDigitalSignal, 1.0, 0)) {
        return fail(QStringLiteral("异常应答后遥测应置无效、值保持，遥信应仍有效"));
    }
    peer->setMode(RtuPeer::Mode::Normal);
    if (!pumpUntil([]() { return analogIs(kAnalogSignal, 100.0, 0); }, kWaitMs)) {
        return fail(QStringLiteral("恢复正常应答后遥测没有回到有效"));
    }
    arp::front::writeStdout(QStringLiteral("link quality: modbus exception marks the point invalid, normal reply restores it\n"));
    return true;
}

bool checkOutage(RtuPeer* peer)
{
    peer->setMode(RtuPeer::Mode::Silent);
    const bool invalid = pumpUntil([]() {
        return analogIs(kAnalogSignal, 100.0, kInvalid) && digitalIs(kDigitalSignal, 1.0, kInvalid);
    }, kWaitMs);
    if (!invalid) {
        return fail(QStringLiteral("对端静默到重试耗尽后，端口下的点应置无效、值保持"));
    }
    peer->setMode(RtuPeer::Mode::Normal);
    const bool valid = pumpUntil([]() {
        return analogIs(kAnalogSignal, 100.0, 0) && digitalIs(kDigitalSignal, 1.0, 0);
    }, kWaitMs);
    if (!valid) {
        return fail(QStringLiteral("对端恢复后点没有回到有效"));
    }
    arp::front::writeStdout(QStringLiteral("link quality: modbus outage marks all points invalid, recovery restores them\n"));
    return true;
}

bool checkControlTiming(RtuPeer* peer, arp::front::ModbusRtuPortChannel* channel)
{
    int result = -1;
    const QMetaObject::Connection conn = QObject::connect(
        channel, &arp::front::PortChannel::controlFinished,
        [&result](qint64, int, int value) { result = value; });
    peer->setMode(RtuPeer::Mode::Delayed);
    peer->clearReadSeen();
    if (!pumpUntil([peer]() { return peer->readSeen(); }, kWaitMs)) {
        QObject::disconnect(conn);
        return fail(QStringLiteral("延迟应答时没有看到读请求"));
    }
    // 读请求正在等应答：这时下发写寄存器。
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    command.CTRLSIGNALID = kControlSignal;
    command.CONTROLTYPE = arp::scada::control_type::ModbusRegister;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.SETTINGVALUE = 42;
    command.controlStep = arp::scada::control_phase::Executing;
    channel->handleCommand(*channel->findControl(kControlSignal), command);
    const bool done = pumpUntil([&result]() { return result >= 0; }, kWaitMs);
    QObject::disconnect(conn);
    if (!done || result != arp::scada::control_result::Success) {
        return fail(QStringLiteral("轮询进行中下发的写命令应排队后发出并成功，结果 %1").arg(result));
    }
    if (peer->writeOverlapped() || peer->writeGapMs() < kMinSilenceMs) {
        return fail(QStringLiteral("写命令打断了读应答，或离上一个应答只隔了 %1 毫秒").arg(peer->writeGapMs()));
    }
    peer->setMode(RtuPeer::Mode::Normal);
    arp::front::writeStdout(QStringLiteral("link quality: write waits for the poll reply and the 3.5 character silence (gap %1 ms)\n")
                                .arg(peer->writeGapMs()));
    return true;
}

bool checkControlDuringOutage(RtuPeer* peer, arp::front::ModbusRtuPortChannel* channel)
{
    int result = -1;
    const QMetaObject::Connection conn = QObject::connect(
        channel, &arp::front::PortChannel::controlFinished,
        [&result](qint64, int, int value) { result = value; });
    const int rebuildsBefore = channel->rebuildCount();
    peer->setMode(RtuPeer::Mode::Silent);
    peer->clearReadSeen();
    if (!pumpUntil([peer]() { return peer->readSeen(); }, kWaitMs)) {
        QObject::disconnect(conn);
        peer->setMode(RtuPeer::Mode::Normal);
        return fail(QStringLiteral("静默期间没有看到读请求"));
    }
    // 读请求正在等应答且对端静默：写命令会先排队，随后读超时触发会话重建，排队中的写命令应立刻报拒绝。
    arp::rtdb::CommandValue command = arp::rtdb::CommandValue();
    command.CTRLSIGNALID = kControlSignal;
    command.CONTROLTYPE = arp::scada::control_type::ModbusRegister;
    command.OPERTYPE = arp::scada::oper_type::Close;
    command.SETTINGVALUE = 99;
    command.controlStep = arp::scada::control_phase::Executing;
    channel->handleCommand(*channel->findControl(kControlSignal), command);
    const bool done = pumpUntil(
        [&result, channel, rebuildsBefore]() {
            return result >= 0 && channel->rebuildCount() > rebuildsBefore;
        },
        kWaitMs);
    QObject::disconnect(conn);
    peer->setMode(RtuPeer::Mode::Normal);
    if (!done || result != arp::scada::control_result::Rejected) {
        return fail(QStringLiteral("会话重建时排队中的 Modbus RTU 写命令应回报拒绝，结果 %1").arg(result));
    }
    arp::front::writeStdout(
        QStringLiteral("link quality: queued modbus rtu write reports rejected when session rebuilds\n"));
    return true;
}

bool checkModbus(arp::front::RtdbSink* sink)
{
    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    RtuPeer peer(&sideB);
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived,
                     [&peer](const QByteArray& bytes) { peer.onRequest(bytes); });
    arp::front::ModbusRtuPortChannel channel(rtuConfig(), sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }
    const bool ready = pumpUntil([]() {
        return analogIs(kAnalogSignal, 100.0, 0) && digitalIs(kDigitalSignal, 1.0, 0);
    }, kWaitMs);
    const bool ok = (ready || fail(QStringLiteral("Modbus RTU 读值没有到达"))) && checkException(&peer)
                    && checkOutage(&peer) && checkControlTiming(&peer, &channel)
                    && checkControlDuringOutage(&peer, &channel);
    channel.stop();
    return ok;
}

bool checkIec104(arp::front::RtdbSink* sink)
{
    arp::front::PeerServer server(arp::front::PeerServer::Kind::Iec104);
    if (!server.listen()) {
        return fail(QStringLiteral("无法监听回环地址"));
    }
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(server.port(), arp::front::kCheckIec104ProtocolId);
    config.kind = arp::front::PortKind::Iec104;
    config.commonAddress = arp::front::kCheckCommonAddress;
    arp::front::PointBinding digital;
    digital.role = arp::protocol::RoleDigital;
    digital.pointId = 1001;
    digital.signalId = kIecDigitalSignal;
    config.points.append(digital);
    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = 1003;
    analog.signalId = kIecAnalogSignal;
    config.points.append(analog);
    arp::front::Iec104PortChannel channel(config, sink);
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }
    const bool ready = pumpUntil([]() {
        return digitalIs(kIecDigitalSignal, 1.0, 0) && analogIs(kIecAnalogSignal, 1000.0, 0);
    }, kWaitMs);
    if (!ready) {
        return fail(QStringLiteral("IEC 104 总召唤的值没有到达"));
    }
    server.closeServer();
    const bool invalid = pumpUntil([]() {
        return digitalIs(kIecDigitalSignal, 1.0, kInvalid) && analogIs(kIecAnalogSignal, 1000.0, kInvalid);
    }, kWaitMs);
    channel.stop();
    if (!invalid) {
        return fail(QStringLiteral("IEC 104 子站断开后端口下的点应置无效、值保持"));
    }
    arp::front::writeStdout(QStringLiteral("link quality: iec104 disconnect marks the port's points invalid\n"));
    return true;
}

arp::front::PortConfig iec104Config(quint16 port, qint64 digitalSignal, qint64 analogSignal)
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(port, arp::front::kCheckIec104ProtocolId);
    config.kind = arp::front::PortKind::Iec104;
    config.commonAddress = arp::front::kCheckCommonAddress;
    arp::front::PointBinding digital;
    digital.role = arp::protocol::RoleDigital;
    digital.pointId = 1001;
    digital.signalId = digitalSignal;
    config.points.append(digital);
    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = 1003;
    analog.signalId = analogSignal;
    config.points.append(analog);
    return config;
}

bool checkStartAndStop(arp::front::RtdbSink* sink)
{
    // 上次运行留下的有效值（前置崩溃前写的）。子站这次不在：监听后马上关掉，端口号没人用。
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::AnalogValue leftAnalog = arp::rtdb::AnalogValue();
    leftAnalog.YCSIGNALID = kLeftAnalogSignal;
    leftAnalog.REALVALUE = 55.0;
    arp::rtdb::DigitalValue leftDigital = arp::rtdb::DigitalValue();
    leftDigital.YXSIGNALID = kLeftDigitalSignal;
    leftDigital.REALVALUE = 1.0;
    if (db.writeYc(leftAnalog) != arp::rtdb::kOk || db.writeYx(leftDigital) != arp::rtdb::kOk) {
        return fail(QStringLiteral("写不进上次留下的值"));
    }
    drainQueues();
    arp::front::PeerServer absent(arp::front::PeerServer::Kind::Iec104);
    if (!absent.listen()) {
        return fail(QStringLiteral("无法监听回环地址"));
    }
    const quint16 absentPort = absent.port();
    absent.closeServer();
    arp::front::Iec104PortChannel silent(
        iec104Config(absentPort, kLeftDigitalSignal, kLeftAnalogSignal), sink);
    QString error;
    if (!silent.start(&error)) {
        return fail(error);
    }
    const bool markedAtStart = analogIs(kLeftAnalogSignal, 55.0, kInvalid)
                               && digitalIs(kLeftDigitalSignal, 1.0, kInvalid);
    silent.stop();
    drainQueues();
    if (!markedAtStart) {
        return fail(QStringLiteral("端口启动时，通讯建立前上次留下的值应置无效、值保持"));
    }

    arp::front::PeerServer server(arp::front::PeerServer::Kind::Iec104);
    if (!server.listen()) {
        return fail(QStringLiteral("无法监听回环地址"));
    }
    arp::front::Iec104PortChannel live(iec104Config(server.port(), kIecDigitalSignal,
                                                    kIecAnalogSignal), sink);
    if (!live.start(&error)) {
        return fail(error);
    }
    const bool ready = pumpUntil([]() {
        return digitalIs(kIecDigitalSignal, 1.0, 0) && analogIs(kIecAnalogSignal, 1000.0, 0);
    }, kWaitMs);
    live.stop();
    drainQueues();
    if (!ready) {
        return fail(QStringLiteral("IEC 104 总召唤的值没有到达"));
    }
    if (!digitalIs(kIecDigitalSignal, 1.0, kInvalid) || !analogIs(kIecAnalogSignal, 1000.0, kInvalid)) {
        return fail(QStringLiteral("端口停止后点应置无效、值保持"));
    }
    arp::front::writeStdout(
        QStringLiteral("link quality: points are invalid until the link is up and after stop\n"));
    return true;
}

bool runCheck()
{
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 256;
    capacity.yxQueue = 256;
    capacity.soeQueue = 64;
    capacity.controlResultQueue = 64;
    if (arp::rtdb::RtdbMng::instance().open(capacity) != arp::rtdb::kOk) {
        return fail(QStringLiteral("无法在进程内建实时库"));
    }
    arp::front::RtdbSink sink(&arp::rtdb::RtdbMng::instance());
    return checkModbus(&sink) && checkIec104(&sink) && checkStartAndStop(&sink);
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kCheckName, "用法：arp_front_link_quality_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front link quality (outage, exception, write timing)\n"));
    return 0;
}
