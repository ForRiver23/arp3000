// arp_front_can_check：CAN 端口通道自检。
// 用进程内内存传输对仿真 CAN 节点，核对：
//   1. 标准帧（11 位）轮询遥信、遥测（浮点）、遥脉，写入实时库；
//   2. 遥控（开关合闸）下发数据帧并收到对端应答后回报成功；
//   3. 对端静默后应答超时、重发、点置无效并重建会话，恢复后回到有效；
//   4. 29 位扩展帧主动上送数据更新。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/can_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/can_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>

#include <cmath>
#include <cstring>
#include <functional>

namespace {

const char kCheckName[] = "arp_front_can_check";
const qint64 kDigitalSignal = 4201;
const qint64 kAnalogSignal = 5201;
const qint64 kPowerSignal = 6201;
const qint64 kControlSignal = 7201;
const qint64 kExtAnalogSignal = 5202;
const int kDigitalCanId = 0x101;
const int kAnalogCanId = 0x102;
const int kPowerCanId = 0x103;
const int kControlCanId = 0x104;
const int kExtCanId = 0x00123456;
const qint64 kInvalid = 0x80;
const int kWaitMs = 5000;

void drainQueues()
{
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::AnalogValue analog;
    while (db.popYc(&analog)) {
    }
    arp::rtdb::DigitalValue digital;
    while (db.popYx(&digital)) {
    }
    arp::rtdb::PowerValue power;
    while (db.popYm(&power)) {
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

QByteArray encodeCanFrame(quint32 id, bool extended, bool remote, quint8 dlc, const quint8* payload)
{
    QByteArray out;
    out.append(static_cast<char>(0xCA));
    quint8 flags = 0;
    if (extended) {
        flags = static_cast<quint8>(flags | 0x01);
    }
    if (remote) {
        flags = static_cast<quint8>(flags | 0x02);
    }
    out.append(static_cast<char>(flags));
    out.append(static_cast<char>((id >> 24) & 0xFF));
    out.append(static_cast<char>((id >> 16) & 0xFF));
    out.append(static_cast<char>((id >> 8) & 0xFF));
    out.append(static_cast<char>(id & 0xFF));
    out.append(static_cast<char>(dlc));
    if (!remote && payload != nullptr) {
        for (int i = 0; i < dlc; ++i) {
            out.append(static_cast<char>(payload[i]));
        }
    }
    return out;
}

QByteArray floatFrame(quint32 id, bool extended, float value)
{
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    quint8 data[4];
    data[0] = static_cast<quint8>((bits >> 24) & 0xFF);
    data[1] = static_cast<quint8>((bits >> 16) & 0xFF);
    data[2] = static_cast<quint8>((bits >> 8) & 0xFF);
    data[3] = static_cast<quint8>(bits & 0xFF);
    return encodeCanFrame(id, extended, false, 4, data);
}

QByteArray u32Frame(quint32 id, bool extended, quint32 value)
{
    quint8 data[4];
    data[0] = static_cast<quint8>((value >> 24) & 0xFF);
    data[1] = static_cast<quint8>((value >> 16) & 0xFF);
    data[2] = static_cast<quint8>((value >> 8) & 0xFF);
    data[3] = static_cast<quint8>(value & 0xFF);
    return encodeCanFrame(id, extended, false, 4, data);
}

arp::front::PortConfig canConfig(bool extended)
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdCan);
    config.port.PORTTYPE = arp::protocol::CommPortTypeCan;
    config.port.IFOPENED = 1;
    config.port.POLLINGINTV = 20;
    config.port.can.PARACANMODE = extended ? 1 : 0;
    config.port.can.PARACANSPEED = 250;
    config.deviceName = QStringLiteral("synthetic-can");
    config.kind = arp::front::PortKind::Can;
    config.timeout.ackTimeoutMs = 200;
    config.timeout.retryLimit = 1;
    config.controlTimeoutMs = 2000;
    return config;
}

bool checkStandardCan(arp::front::RtdbSink* sink)
{
    arp::front::PortConfig config = canConfig(false);
    arp::front::PointBinding digital;
    digital.role = arp::protocol::RoleDigital;
    digital.pointId = kDigitalCanId;
    digital.signalId = kDigitalSignal;
    config.points.append(digital);

    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = kAnalogCanId;
    analog.signalId = kAnalogSignal;
    config.points.append(analog);

    arp::front::PointBinding power;
    power.role = arp::protocol::RolePower;
    power.pointId = kPowerCanId;
    power.signalId = kPowerSignal;
    config.points.append(power);

    arp::front::ControlBinding control;
    control.ctrlSignalId = kControlSignal;
    control.pointId = kControlCanId;
    config.controls.append(control);

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);

    arp::protocol::ProtocolName peerName;
    peerName.protocolId = arp::front::kProtocolIdCan;
    arp::protocol::CanSession peerSession(peerName);
    peerSession.setCommPort(config.port);

    bool silent = false;
    int controlBytes = -1;
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray& bytes) {
        peerSession.feed(bytes);
        arp::protocol::CanFrame req;
        while (peerSession.takeFrame(&req)) {
            if (silent || req.error != arp::protocol::SessionOk) {
                continue;
            }
            if (req.remote) {
                if (req.identifier == static_cast<quint32>(kDigitalCanId)) {
                    const quint8 payload[1] = {1};
                    sideB.write(encodeCanFrame(req.identifier, false, false, 1, payload));
                } else if (req.identifier == static_cast<quint32>(kAnalogCanId)) {
                    sideB.write(floatFrame(req.identifier, false, 36.5f));
                } else if (req.identifier == static_cast<quint32>(kPowerCanId)) {
                    sideB.write(u32Frame(req.identifier, false, 12345u));
                }
            } else if (req.identifier == static_cast<quint32>(kControlCanId) && req.dlc >= 1) {
                controlBytes = req.data[0];
                const quint8 ack[1] = {req.data[0]};
                sideB.write(encodeCanFrame(req.identifier, false, false, 1, ack));
            }
        }
    });

    arp::front::CanPortChannel channel(config, sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }

    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    const bool ready = pumpUntil(
        [&db]() {
            arp::rtdb::DigitalValue d = arp::rtdb::DigitalValue();
            arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
            arp::rtdb::PowerValue p = arp::rtdb::PowerValue();
            return db.readYx(kDigitalSignal, &d) && d.REALVALUE == 1.0 && d.STATUS == 0
                   && db.readYc(kAnalogSignal, &a) && std::fabs(a.REALVALUE - 36.5) < 1e-3 && a.STATUS == 0
                   && db.readPower(kPowerSignal, &p) && p.REALVALUE == 12345.0 && p.STATUS == 0;
        },
        kWaitMs);
    if (!ready) {
        channel.stop();
        return fail(QStringLiteral("CAN 标准帧轮询的遥信、遥测、遥脉没有到达"));
    }
    arp::front::writeStdout(
        QStringLiteral("can: standard poll ok (yx 4201=1, yc 5201=36.5, ym 6201=12345)\n"));

    // 遥控合闸：下发到 kControlCanId，对端回确认帧。
    int controlResult = -1;
    const QMetaObject::Connection conn = QObject::connect(
        &channel, &arp::front::PortChannel::controlFinished,
        [&controlResult](qint64, int, int value) { controlResult = value; });
    arp::rtdb::CommandValue cmd = arp::rtdb::CommandValue();
    cmd.CTRLSIGNALID = kControlSignal;
    cmd.CONTROLTYPE = arp::scada::control_type::SinglePoint;
    cmd.OPERTYPE = arp::scada::oper_type::Close;
    cmd.controlStep = arp::scada::control_phase::Executing;
    if (!pumpUntil([&channel, &cmd]() {
            return channel.handleCommand(*channel.findControl(kControlSignal), cmd);
        }, kWaitMs)) {
        QObject::disconnect(conn);
        channel.stop();
        return fail(QStringLiteral("CAN 遥控命令不被通道接受"));
    }
    // 轮询刚好占着线路时 handleCommand 会回报 Rejected，再等一帧重试一次；若已在处理则直接等结果。
    if (controlResult == arp::scada::control_result::Rejected) {
        controlResult = -1;
        // 停一下等当前轮询应答回来再发。
        pumpUntil([&controlBytes]() { return controlBytes >= 0; }, 50);
        channel.handleCommand(*channel.findControl(kControlSignal), cmd);
    }
    const bool cmdOk = pumpUntil([&controlResult]() { return controlResult >= 0; }, kWaitMs);
    QObject::disconnect(conn);
    if (!cmdOk || controlResult != arp::scada::control_result::Success || controlBytes != 1) {
        channel.stop();
        return fail(QStringLiteral("CAN 遥控应成功并下发值 1，实际结果 %1 值 %2")
                        .arg(controlResult)
                        .arg(controlBytes));
    }
    arp::front::writeStdout(QStringLiteral("can: control frame sent and acknowledged\n"));

    // 越界/NaN 设点应立即回报 Rejected，不得发帧。
    controlResult = -1;
    const QMetaObject::Connection rejConn = QObject::connect(
        &channel, &arp::front::PortChannel::controlFinished,
        [&controlResult](qint64, int, int value) { controlResult = value; });
    arp::rtdb::CommandValue badSet = arp::rtdb::CommandValue();
    badSet.CTRLSIGNALID = kControlSignal;
    badSet.CONTROLTYPE = arp::scada::control_type::SetpointScaled;
    badSet.OPERTYPE = arp::scada::oper_type::Close;
    badSet.SETTINGVALUE = 99999.0;
    badSet.controlStep = arp::scada::control_phase::Executing;
    channel.handleCommand(*channel.findControl(kControlSignal), badSet);
    const bool badRejected = pumpUntil([&controlResult]() { return controlResult >= 0; }, kWaitMs);
    QObject::disconnect(rejConn);
    if (!badRejected || controlResult != arp::scada::control_result::Rejected) {
        channel.stop();
        return fail(QStringLiteral("CAN 越界设点应直接回报拒绝，实际 %1").arg(controlResult));
    }

    // 对端静默：超时重建，点置无效；恢复后回到有效。
    const int rebuildsBefore = channel.rebuildCount();
    silent = true;
    const bool invalid = pumpUntil(
        [&db, &channel, rebuildsBefore]() {
            arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
            arp::rtdb::DigitalValue d = arp::rtdb::DigitalValue();
            return channel.rebuildCount() > rebuildsBefore && db.readYc(kAnalogSignal, &a)
                   && a.STATUS == kInvalid && db.readYx(kDigitalSignal, &d) && d.STATUS == kInvalid;
        },
        kWaitMs);
    if (!invalid) {
        channel.stop();
        return fail(QStringLiteral("CAN 对端静默后应超时重建并将点置无效"));
    }
    silent = false;
    const bool recovered = pumpUntil(
        [&db]() {
            arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
            arp::rtdb::DigitalValue d = arp::rtdb::DigitalValue();
            return db.readYc(kAnalogSignal, &a) && a.STATUS == 0 && db.readYx(kDigitalSignal, &d)
                   && d.STATUS == 0;
        },
        kWaitMs);
    channel.stop();
    if (!recovered) {
        return fail(QStringLiteral("CAN 对端恢复后点没有回到有效"));
    }
    arp::front::writeStdout(QStringLiteral("can: outage rebuild invalidates points and recovers\n"));
    return true;
}

bool checkExtendedCan(arp::front::RtdbSink* sink)
{
    arp::front::PortConfig config = canConfig(true);
    config.port.POLLINGINTV = 60000;  // 本段只测主动上送的 29 位扩展帧
    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = kExtCanId;
    analog.signalId = kExtAnalogSignal;
    config.points.append(analog);

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);

    arp::front::CanPortChannel channel(config, sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }

    // 主动上送一帧 29 位扩展数据帧（大端 int16 = -250）。
    const quint16 raw = static_cast<quint16>(static_cast<qint16>(-250));
    const quint8 payload[2] = {static_cast<quint8>((raw >> 8) & 0xFF), static_cast<quint8>(raw & 0xFF)};
    sideB.write(encodeCanFrame(static_cast<quint32>(kExtCanId), true, false, 2, payload));

    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    const bool ok = pumpUntil(
        [&db]() {
            arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
            return db.readYc(kExtAnalogSignal, &a) && a.REALVALUE == -250.0 && a.STATUS == 0;
        },
        kWaitMs);
    channel.stop();
    if (!ok) {
        return fail(QStringLiteral("CAN 29 位扩展帧主动上送没有写入实时库"));
    }
    arp::front::writeStdout(QStringLiteral("can: extended 29-bit unsolicited frame ok (yc 5202=-250)\n"));
    return true;
}

// P1-4 回归：CAN 遥测应用统一的工程量换算系数。
bool checkCanEngineering(arp::front::RtdbSink* sink)
{
    arp::front::PortConfig config = canConfig(true);
    config.port.POLLINGINTV = 60000;
    static const qint64 kScaledSignal = 5209;
    arp::front::PointBinding analog;
    analog.role = arp::protocol::RoleAnalog;
    analog.pointId = kExtCanId;
    analog.signalId = kScaledSignal;
    analog.analogTimesPara = 0.1;
    analog.analogAddPara = 5.0;
    analog.analogPtOrCt = 2.0;
    config.points.append(analog);

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);

    arp::front::CanPortChannel channel(config, sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        return fail(error);
    }
    const quint16 raw = static_cast<quint16>(static_cast<qint16>(-250));
    const quint8 payload[2] = {static_cast<quint8>((raw >> 8) & 0xFF), static_cast<quint8>(raw & 0xFF)};
    sideB.write(encodeCanFrame(static_cast<quint32>(kExtCanId), true, false, 2, payload));

    // (-250 * 0.1 + 5.0) * 2.0 = -40.0
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    const bool ok = pumpUntil(
        [&db]() {
            arp::rtdb::AnalogValue a = arp::rtdb::AnalogValue();
            return db.readYc(kScaledSignal, &a) && std::fabs(a.REALVALUE - (-40.0)) < 1e-6 && a.STATUS == 0;
        },
        kWaitMs);
    channel.stop();
    if (!ok) {
        return fail(QStringLiteral("CAN 遥测工程量换算结果与预期不符"));
    }
    arp::front::writeStdout(QStringLiteral("can engineering: raw -250 -> eng -40.0 ok\n"));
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
    return checkStandardCan(&sink) && checkExtendedCan(&sink) && checkCanEngineering(&sink);
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kCheckName, "用法：arp_front_can_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front CAN port channel (poll, control, outage, extended frame)\n"));
    return 0;
}
