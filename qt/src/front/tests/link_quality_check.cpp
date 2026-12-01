// arp_front_link_quality_check：通讯中断与异常应答时点的品质。
// 1. Modbus RTU（内存传输对仿真 RTU 对端）：
//    - 遥信值不变时轮询不再入遥信队列，变位时入一条（遥测照旧每轮入队）；
//    - 对端对读保持寄存器回异常应答（功能码 83）：该遥测置无效（IV）、值保持，遥信不受影响、照常轮询，
//      不重发、不重建会话；恢复后回到有效；
//    - 对端对读保持寄存器回格式不对的应答（01 03 00，字节数 0）：同上，只置这一个点无效，
//      同端口的遥信照常刷新（以前整个端口卡住、60 秒后全部置无效）；
//    - 对端静默到重试耗尽：端口下的遥测、遥信都置无效、值保持，用时按配置的应答超时（几百毫秒）；
//      对端恢复后回到有效；
//    - 对端延迟应答时下发写寄存器：写命令不被拒绝，等读应答收完、再过 3.5 个字符的静默才发出。
// 1b. Modbus TCP（内存传输对仿真 TCP 对端）：格式不对的应答只置本点无效；对端静默时按配置的应答超时
//    判中断（以前 TCP 通道不设超时，一直是 15 秒、共 60 秒）。以上用户 2026-11-23「修modebus」。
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
#include "arp/front/modbus_tcp_port_channel.h"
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
const qint64 kTcpAnalogSignal = 5102;
const qint64 kTcpDigitalSignal = 4102;
const qint64 kTcpPowerSignal = 6102;
// 配置的应答超时 200 毫秒、重发 1 次：静默到判中断约 400 毫秒，加上轮询与事件循环的余量。
const qint64 kOutageLimitMs = 1500;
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

// 仿真 Modbus 对端（RTU 或 TCP）外加几种行为：异常应答、格式不对的应答、静默、延迟应答；
// 记下写请求到达时离上一次应答过了多久，以及读保持寄存器、读离散输入各收到多少次。
class RtuPeer {
public:
    enum class Mode { Normal, HoldingException, HoldingMalformed, Silent, Delayed };

    explicit RtuPeer(arp::front::MemoryByteTransport* side, bool tcp = false)
        : m_side(side), m_tcp(tcp), m_sim(1), m_mode(Mode::Normal), m_clock(), m_lastReplyMs(-1),
          m_replyPending(false), m_writeGapMs(-1), m_writeOverlapped(false), m_readSeen(false),
          m_holdingReads(0), m_discreteReads(0)
    {
        m_sim.setHolding(0, 100);
        m_sim.setHolding(1, 2345);
        m_sim.setDiscrete(19, 1);
        m_clock.start();
    }

    void setMode(Mode mode) { m_mode = mode; }
    void setDiscrete(quint16 channel, quint8 value) { m_sim.setDiscrete(channel, value); }
    qint64 writeGapMs() const { return m_writeGapMs; }
    bool writeOverlapped() const { return m_writeOverlapped; }
    bool readSeen() const { return m_readSeen; }
    void clearReadSeen() { m_readSeen = false; }
    int holdingReads() const { return m_holdingReads; }
    int discreteReads() const { return m_discreteReads; }

    void onRequest(const QByteArray& bytes)
    {
        // TCP 的 PDU 在 7 字节 MBAP 之后，功能码是第 8 字节；RTU 是第 2 字节。
        const int functionAt = m_tcp ? 7 : 1;
        const quint8 function =
            bytes.size() > functionAt ? static_cast<quint8>(bytes.at(functionAt)) : 0;
        if (function == 6) {
            m_writeOverlapped = m_writeOverlapped || m_replyPending;
            m_writeGapMs = m_lastReplyMs < 0 ? -1 : m_clock.elapsed() - m_lastReplyMs;
        } else {
            m_readSeen = true;
        }
        m_holdingReads += function == 3 ? 1 : 0;
        m_discreteReads += function == 2 ? 1 : 0;
        if (m_mode == Mode::Silent) {
            return;
        }
        const bool holdingFault =
            m_mode == Mode::HoldingException || m_mode == Mode::HoldingMalformed;
        if (holdingFault && function == 3) {
            // 异常应答 01 83 02（非法数据地址）；格式不对的应答 01 03 00（字节数 0）。
            QByteArray pdu;
            pdu.append(static_cast<char>(1));
            if (m_mode == Mode::HoldingException) {
                pdu.append(static_cast<char>(0x83)).append(static_cast<char>(2));
            } else {
                pdu.append(static_cast<char>(3)).append(static_cast<char>(0));
            }
            send(frame(bytes, pdu));
            return;
        }
        QByteArray reply;
        if (m_tcp) {
            m_sim.replyTcp(bytes, &reply);
        } else {
            m_sim.replyRtu(bytes, &reply);
        }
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
    // 单元标识加 PDU 打成一帧：RTU 加 CRC，TCP 加与请求同事务号的 MBAP。
    QByteArray frame(const QByteArray& request, const QByteArray& unitAndPdu) const
    {
        QByteArray out;
        if (m_tcp) {
            out = request.left(2);
            out.append(static_cast<char>(0)).append(static_cast<char>(0));
            out.append(static_cast<char>(0)).append(static_cast<char>(unitAndPdu.size()));
            out.append(unitAndPdu);
            return out;
        }
        out = unitAndPdu;
        const quint16 crc = crc16(out);
        out.append(static_cast<char>(crc & 0xFF)).append(static_cast<char>(crc >> 8));
        return out;
    }

    void send(const QByteArray& reply)
    {
        m_side->write(reply);
        m_lastReplyMs = m_clock.elapsed();
    }

    arp::front::MemoryByteTransport* m_side;
    bool m_tcp;
    arp::protocol::test::ModbusSimPeer m_sim;
    Mode m_mode;
    QElapsedTimer m_clock;
    qint64 m_lastReplyMs;
    bool m_replyPending;
    qint64 m_writeGapMs;
    bool m_writeOverlapped;
    bool m_readSeen;
    int m_holdingReads;
    int m_discreteReads;
};

arp::front::PortConfig rtuConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdModbusRtu);
    config.port.PORTTYPE = arp::protocol::CommPortTypeSerial;
    config.port.POLLINGINTV = 20;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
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

// 取走遥信队列，数一数信号 signalId 的条数，lastValue 是最后一条的值。
int popDigitalCount(qint64 signalId, double* lastValue)
{
    int count = 0;
    arp::rtdb::DigitalValue digital;
    while (arp::rtdb::RtdbMng::instance().popYx(&digital)) {
        if (digital.YXSIGNALID == signalId) {
            ++count;
            *lastValue = digital.REALVALUE;
        }
    }
    return count;
}

int popAnalogCount(qint64 signalId)
{
    int count = 0;
    arp::rtdb::AnalogValue analog;
    while (arp::rtdb::RtdbMng::instance().popYc(&analog)) {
        count += analog.YCSIGNALID == signalId ? 1 : 0;
    }
    return count;
}

// 跑 ms 毫秒事件循环，不取队列（pumpUntil 每轮都取空队列，数不了入队条数）。
void pumpFor(int ms)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
}

// 遥信值不变：轮询不入遥信队列（遥测照旧每轮入队）；变位：入一条。
bool checkQueueOnChange(RtuPeer* peer)
{
    double last = -1.0;
    popDigitalCount(kDigitalSignal, &last);
    popAnalogCount(kAnalogSignal);
    const int readsBefore = peer->discreteReads();
    pumpFor(600);
    const int polled = peer->discreteReads() - readsBefore;
    const int unchanged = popDigitalCount(kDigitalSignal, &last);
    const int analogQueued = popAnalogCount(kAnalogSignal);
    if (polled < 5 || unchanged != 0 || analogQueued < 5) {
        return fail(QStringLiteral("遥信不变时不应入队：轮询 %1 次，遥信入队 %2 条，遥测入队 %3 条")
                        .arg(polled)
                        .arg(unchanged)
                        .arg(analogQueued));
    }
    peer->setDiscrete(19, 0);
    if (!pumpUntil([]() { return digitalIs(kDigitalSignal, 0.0, 0); }, kWaitMs)) {
        return fail(QStringLiteral("遥信变位没有写到断面"));
    }
    pumpFor(300);
    const int changed = popDigitalCount(kDigitalSignal, &last);
    if (changed != 1 || last != 0.0) {
        return fail(QStringLiteral("遥信变位应入队一条，实际 %1 条").arg(changed));
    }
    peer->setDiscrete(19, 1);
    if (!pumpUntil([]() { return digitalIs(kDigitalSignal, 1.0, 0); }, kWaitMs)) {
        return fail(QStringLiteral("遥信变回后没有写到断面"));
    }
    drainQueues();
    arp::front::writeStdout(QStringLiteral("link quality: modbus digital unchanged over %1 polls queued 0, change queued 1 (analog queued %2)\n")
                                .arg(polled)
                                .arg(analogQueued));
    return true;
}

// 一个点的应答出错（异常应答或格式不对）：只这个遥测置无效、值保持；同端口的遥信照常轮询、保持有效；
// 不重发（读请求数随轮询增长，不卡在一个点上）、不重建会话。恢复正常应答后遥测回到有效。
bool checkPointError(RtuPeer* peer, arp::front::PortChannel* channel, RtuPeer::Mode mode,
                     qint64 analogSignal, qint64 digitalSignal, const QString& what)
{
    const int rebuilds = channel->rebuildCount();
    QElapsedTimer timer;
    timer.start();
    peer->setMode(mode);
    if (!pumpUntil([analogSignal]() { return analogIs(analogSignal, 100.0, kInvalid); }, kWaitMs)) {
        return fail(what + QStringLiteral("：遥测没有置无效"));
    }
    const qint64 markedMs = timer.elapsed();
    const int holding = peer->holdingReads();
    const int discrete = peer->discreteReads();
    pumpFor(600);
    const int holdingMore = peer->holdingReads() - holding;
    const int discreteMore = peer->discreteReads() - discrete;
    if (!digitalIs(digitalSignal, 1.0, 0) || !analogIs(analogSignal, 100.0, kInvalid)) {
        return fail(what + QStringLiteral("：应只置这个遥测无效，同端口的遥信应仍有效"));
    }
    if (discreteMore < 5 || holdingMore < 5) {
        return fail(what + QStringLiteral("：端口卡住了，600 毫秒里只读了遥信 %1 次、保持寄存器 %2 次")
                               .arg(discreteMore)
                               .arg(holdingMore));
    }
    if (channel->rebuildCount() != rebuilds) {
        return fail(what + QStringLiteral("：不应判通讯中断、重建会话"));
    }
    peer->setMode(RtuPeer::Mode::Normal);
    if (!pumpUntil([analogSignal]() { return analogIs(analogSignal, 100.0, 0); }, kWaitMs)) {
        return fail(what + QStringLiteral("：恢复正常应答后遥测没有回到有效"));
    }
    arp::front::writeStdout(QStringLiteral("link quality: %1 marks only its point invalid after %2 ms, other point keeps polling (%3 reads in 600 ms), no rebuild\n")
                                .arg(what)
                                .arg(markedMs)
                                .arg(discreteMore));
    return true;
}

bool checkOutage(RtuPeer* peer, qint64 analogSignal, qint64 digitalSignal, const QString& what)
{
    QElapsedTimer timer;
    timer.start();
    peer->setMode(RtuPeer::Mode::Silent);
    const bool invalid = pumpUntil([analogSignal, digitalSignal]() {
        return analogIs(analogSignal, 100.0, kInvalid) && digitalIs(digitalSignal, 1.0, kInvalid);
    }, kWaitMs);
    const qint64 detectMs = timer.elapsed();
    if (!invalid) {
        return fail(what + QStringLiteral("：对端静默到重试耗尽后，端口下的点应置无效、值保持"));
    }
    if (detectMs > kOutageLimitMs) {
        return fail(what + QStringLiteral("：判中断用了 %1 毫秒，没有按配置的应答超时").arg(detectMs));
    }
    timer.restart();
    peer->setMode(RtuPeer::Mode::Normal);
    const bool valid = pumpUntil([analogSignal, digitalSignal]() {
        return analogIs(analogSignal, 100.0, 0) && digitalIs(digitalSignal, 1.0, 0);
    }, kWaitMs);
    if (!valid) {
        return fail(what + QStringLiteral("：对端恢复后点没有回到有效"));
    }
    arp::front::writeStdout(QStringLiteral("link quality: %1 outage marks all points invalid in %2 ms, recovery restores them in %3 ms\n")
                                .arg(what)
                                .arg(detectMs)
                                .arg(timer.elapsed()));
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
    const bool ok = (ready || fail(QStringLiteral("Modbus RTU 读值没有到达")))
                    && checkQueueOnChange(&peer)
                    && checkPointError(&peer, &channel, RtuPeer::Mode::HoldingException, kAnalogSignal,
                                       kDigitalSignal, QStringLiteral("modbus rtu exception reply"))
                    && checkPointError(&peer, &channel, RtuPeer::Mode::HoldingMalformed, kAnalogSignal,
                                       kDigitalSignal, QStringLiteral("modbus rtu malformed reply"))
                    && checkOutage(&peer, kAnalogSignal, kDigitalSignal, QStringLiteral("modbus rtu"))
                    && checkControlTiming(&peer, &channel)
                    && checkControlDuringOutage(&peer, &channel);
    channel.stop();
    return ok;
}

// Modbus TCP 通道：内存传输对仿真 TCP 对端。应答超时取 PortConfig.timeout（200 毫秒、重发 1 次）。
bool checkModbusTcp(arp::front::RtdbSink* sink)
{
    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    RtuPeer peer(&sideB, true);
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived,
                     [&peer](const QByteArray& bytes) { peer.onRequest(bytes); });
    arp::front::PortConfig config = rtuConfig();
    // 内存传输不真连网，端口号只要让会话认为网口参数齐全。
    config.port = arp::front::checkPortFor(502, arp::front::kCheckModbusProtocolId);
    config.port.POLLINGINTV = 20;
    config.kind = arp::front::PortKind::ModbusTcp;
    config.points[0].signalId = kTcpAnalogSignal;
    config.points[1].signalId = kTcpDigitalSignal;
    arp::front::PointBinding power;
    power.role = arp::protocol::RolePower;
    power.pointId = 1;
    power.signalId = kTcpPowerSignal;
    config.points.append(power);
    config.controls.clear();
    arp::front::ModbusTcpPortChannel channel(config, sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }
    const bool ready = pumpUntil([]() {
        arp::rtdb::PowerValue ym = arp::rtdb::PowerValue();
        return analogIs(kTcpAnalogSignal, 100.0, 0) && digitalIs(kTcpDigitalSignal, 1.0, 0)
               && arp::rtdb::RtdbMng::instance().readPower(kTcpPowerSignal, &ym)
               && ym.REALVALUE == 2345.0 && ym.STATUS == 0;
    }, kWaitMs);
    const bool ok = (ready || fail(QStringLiteral("Modbus TCP 读值没有到达")))
                    && checkPointError(&peer, &channel, RtuPeer::Mode::HoldingMalformed, kTcpAnalogSignal,
                                       kTcpDigitalSignal, QStringLiteral("modbus tcp malformed reply"))
                    && checkPointError(&peer, &channel, RtuPeer::Mode::HoldingException, kTcpAnalogSignal,
                                       kTcpDigitalSignal, QStringLiteral("modbus tcp exception reply"))
                    && checkOutage(&peer, kTcpAnalogSignal, kTcpDigitalSignal, QStringLiteral("modbus tcp"));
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

    // 主机降备待命（stop(false)）：不得触发 transportDisconnected 将热备断面误刷成 IV；
    // 且端口状态遥信 AYXID/BYXID 在全断/停机时应豁免置 IV，保持可信值。
    arp::front::PortConfig demoteCfg =
        iec104Config(server.port(), kIecDigitalSignal, kIecAnalogSignal);
    demoteCfg.binding.doubleNet = 1;
    demoteCfg.binding.bDoubleNet = 1;
    demoteCfg.binding.aYxId = kIecDigitalSignal + 100;
    demoteCfg.binding.bYxId = kIecDigitalSignal + 101;
    arp::front::PointBinding statusYx;
    statusYx.role = arp::protocol::RoleDigital;
    statusYx.pointId = 9001;
    statusYx.signalId = demoteCfg.binding.aYxId;
    demoteCfg.points.append(statusYx);
    arp::rtdb::DigitalValue statusInit = arp::rtdb::DigitalValue();
    statusInit.YXSIGNALID = demoteCfg.binding.aYxId;
    statusInit.REALVALUE = 0.0;
    statusInit.STATUS = 0;
    db.writeYx(statusInit);
    arp::front::Iec104PortChannel demote(demoteCfg, sink);
    if (!demote.start(&error)) {
        return fail(error);
    }
    const bool demoteReady = pumpUntil([]() {
        return digitalIs(kIecDigitalSignal, 1.0, 0) && analogIs(kIecAnalogSignal, 1000.0, 0);
    }, kWaitMs);
    demote.stop(false);
    drainQueues();
    if (!demoteReady) {
        return fail(QStringLiteral("降备用例 IEC 104 总召唤值未到达"));
    }
    if (!digitalIs(kIecDigitalSignal, 1.0, 0) || !analogIs(kIecAnalogSignal, 1000.0, 0)) {
        return fail(QStringLiteral("stop(false) 主机降备待命时不应把有效断面刷成 IV"));
    }
    if (!digitalIs(demoteCfg.binding.aYxId, 0.0, 0)) {
        return fail(QStringLiteral("通道状态遥信 AYXID 在启动置无效时应豁免 IV，保持可信状态"));
    }

    // 多从站共总线单机掉电隔离：从站 1、2、3 共用一口，从站 2 静默时不饿死从站 3、不置从站 1/3 为 IV、不重建会话。
    arp::front::MemoryByteTransport* masterSide = new arp::front::MemoryByteTransport;
    arp::front::MemoryByteTransport* busSide = new arp::front::MemoryByteTransport;
    arp::front::MemoryByteTransport::pair(masterSide, busSide);
    QObject::connect(busSide, &arp::front::ByteTransport::bytesReceived, busSide,
                     [busSide](const QByteArray& bytes) {
                         if (bytes.size() < 8) {
                             return;
                         }
                         const quint8 slave = static_cast<quint8>(bytes.at(0));
                         if (slave == 2) {
                             // 模拟 2 号从站断电无应答。
                             return;
                         }
                         arp::protocol::ModbusMessage resp;
                         resp.slaveAddress = slave;
                         resp.function = arp::protocol::ModbusReadHoldingRegisters;
                         resp.quantity = 1;
                         resp.isResponse = true;
                         resp.registers.append(static_cast<quint16>(slave == 1 ? 111 : 333));
                         QByteArray wire;
                         if (arp::protocol::ModbusRtuSession::encodeResponse(resp, &wire)
                             == arp::protocol::SessionOk) {
                             busSide->write(wire);
                         }
                     });
    arp::front::PortConfig busCfg;
    busCfg.kind = arp::front::PortKind::ModbusRtu;
    busCfg.port.PORTID = 905;
    busCfg.port.IFOPENED = 1;
    busCfg.port.PORTTYPE = arp::protocol::CommPortTypeSerial485;
    busCfg.port.PORTPROTOCOLID = arp::front::kProtocolIdModbusRtu;
    busCfg.port.POLLINGINTV = 40;
    busCfg.port.serial.PARAASYNBAUD = 115200;
    busCfg.port.serial.PARAASYNDATABIT = 8;
    busCfg.port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
    busCfg.port.serial.PARAASYNCHECKBIT = arp::protocol::SerialParityNone;
    busCfg.timeout.ackTimeoutMs = 80;
    busCfg.timeout.retryLimit = 1;
    busCfg.slaveAddress = 1;
    for (int s = 1; s <= 3; ++s) {
        arp::front::PointBinding pt;
        pt.role = arp::protocol::RoleAnalog;
        pt.pointId = 10;
        pt.signalId = 9100 + s;
        pt.deviceAddress = s;
        busCfg.points.append(pt);
    }
    arp::front::ModbusRtuPortChannel busChan(busCfg, sink);
    busChan.setTransports(masterSide, nullptr);
    if (!busChan.start(&error)) {
        delete busSide;
        return fail(error);
    }
    masterSide->open();
    busSide->open();
    const bool busIsolated = pumpUntil([]() {
        return analogIs(9101, 111.0, 0) && analogIs(9102, 0.0, kInvalid)
               && analogIs(9103, 333.0, 0);
    }, kWaitMs);
    const int busRebuilds = busChan.rebuildCount();
    busChan.stop(false);
    delete busSide;
    delete masterSide;
    drainQueues();
    if (!busIsolated || busRebuilds != 0) {
        return fail(QStringLiteral("多从站共总线单机掉电隔离失败：隔离=%1，重建次数=%2")
                        .arg(busIsolated)
                        .arg(busRebuilds));
    }

    arp::front::writeStdout(
        QStringLiteral("link quality: points are invalid until the link is up and after stop; stop(false) keeps image valid; multi-slave dead unit isolated\n"));
    return true;
}

bool runCheck()
{
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.powerPoints = 16;
    capacity.ycQueue = 256;
    capacity.yxQueue = 256;
    capacity.ymQueue = 256;
    capacity.soeQueue = 64;
    capacity.controlResultQueue = 64;
    if (arp::rtdb::RtdbMng::instance().open(capacity) != arp::rtdb::kOk) {
        return fail(QStringLiteral("无法在进程内建实时库"));
    }
    arp::front::RtdbSink sink(&arp::rtdb::RtdbMng::instance());
    return checkModbus(&sink) && checkModbusTcp(&sink) && checkIec104(&sink) && checkStartAndStop(&sink);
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
    arp::front::writeStdout(QStringLiteral("PASS: front link quality (outage, exception, malformed reply, queue on change, write timing)\n"));
    return 0;
}
