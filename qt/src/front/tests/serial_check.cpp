// arp_front_serial_check：串口通道自检（Modbus RTU）。
// 没有虚拟串口时，用进程内的内存传输代替串口（MemoryByteTransport），另一端接仿真 RTU 对端。
// 核对：读遥测、遥信；对端静默后应答超时、重发、通道重建；对端恢复后数据继续更新。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/rtdb/rtdb_mng.h"
#include "sim_peer.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>

#include <cmath>
#include <cstring>
#include <functional>

namespace {

const char kSerialCheckName[] = "arp_front_serial_check";
const qint64 kAnalogSignal = 5001;
const qint64 kDigitalSignal = 4001;
const int kWaitMs = 5000;

bool pumpUntil(const std::function<bool()> &done, int timeoutMs)
{
    QElapsedTimer timer;
    timer.start();
    while (!done()) {
        if (timer.elapsed() > timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

bool fail(const char *step)
{
    arp::front::writeErrorLine(kSerialCheckName, QString::fromUtf8(step));
    return false;
}

arp::front::PortConfig rtuPortConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdModbusRtu);
    // 串口端口：PORTTYPE=2，停止位编码 0=1 位（来自 CFGCOMMPORT 的 PARAASYN* 列）。
    config.port.PORTTYPE = arp::protocol::CommPortTypeSerial;
    config.port.POLLINGINTV = 20;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
    config.port.serial.PARAASYNCHECKBIT = 0;
    config.deviceName = QStringLiteral("synthetic-serial");
    config.kind = arp::front::PortKind::ModbusRtu;
    config.slaveAddress = 1;
    // 应答超时 300 毫秒，重发 2 次：静默对端下会看到 3 次同样的请求，然后通道超时重建。
    config.timeout.ackTimeoutMs = 300;
    config.timeout.retryLimit = 2;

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
    return config;
}

bool runCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 16;
    capacity.digitalPoints = 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 64;
    capacity.commandQueue = 64;
    capacity.controlResultQueue = 64;
    if (db.open(capacity) != arp::rtdb::kOk) {
        return fail("无法在进程内建实时库");
    }

    // 内存传输两端：A 是通道侧，B 是仿真 RTU 对端。
    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    arp::protocol::test::ModbusSimPeer peer(1);
    bool silent = false;
    int requests = 0;
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requests;
        if (silent) {
            return;
        }
        QByteArray reply;
        peer.replyRtu(bytes, &reply);
        if (!reply.isEmpty()) {
            sideB.write(reply);
        }
    });

    arp::front::RtdbSink sink(&db);
    arp::front::ModbusRtuPortChannel channel(rtuPortConfig(), &sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kSerialCheckName, error);
        return false;
    }

    // 1. 读遥测、遥信。
    const auto values = [&db]() {
        arp::rtdb::AnalogValue analog;
        arp::rtdb::DigitalValue digital;
        return db.readYc(kAnalogSignal, &analog) && analog.REALVALUE == 100.0
            && db.readYx(kDigitalSignal, &digital) && digital.REALVALUE == 1.0;
    };
    if (!pumpUntil(values, kWaitMs)) {
        return fail("串口读取的遥测、遥信与仿真对端不符");
    }
    arp::rtdb::AnalogValue before;
    db.readYc(kAnalogSignal, &before);
    arp::front::writeStdout(QStringLiteral("serial: rtu values ok, analog 5001 = 100, digital 4001 = on\n"));

    // 2. 对端静默：应答超时，同一请求重发，通道判超时后重建会话。
    const int requestsBefore = requests;
    silent = true;
    const auto rebuilt = [&channel]() { return channel.rebuildCount() >= 1; };
    if (!pumpUntil(rebuilt, kWaitMs)) {
        return fail("静默期间通道没有超时重建");
    }
    const int retried = requests - requestsBefore;
    if (retried < 3) {
        arp::front::writeErrorLine(kSerialCheckName,
                                   QStringLiteral("静默期间请求只发了 %1 次，应至少 3 次（首发加 2 次重发）")
                                       .arg(retried));
        return false;
    }
    arp::front::writeStdout(QStringLiteral("serial: silent peer, %1 requests (1 + 2 retries), channel rebuilt\n")
                                .arg(retried));

    // 3. 对端恢复：数据继续更新，时标晚于静默前。
    silent = false;
    const auto recovered = [&db, &before]() {
        arp::rtdb::AnalogValue now;
        return db.readYc(kAnalogSignal, &now) && now.CURRENTTIMETAG > before.CURRENTTIMETAG;
    };
    if (!pumpUntil(recovered, kWaitMs)) {
        return fail("对端恢复后遥测没有继续更新");
    }
    channel.stop();
    return true;
}

// 双串口切换：A、B 两侧各一条内存线路，各接一个仿真 RTU 对端。A 侧对端静默并断开后，会话切到 B 侧，数据继续更新。
bool runDualCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::front::PortConfig config = rtuPortConfig();
    config.binding.doubleNet = 1;
    config.deviceNameB = QStringLiteral("synthetic-serial-b");

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport peerSideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport peerSideB;
    arp::front::MemoryByteTransport::pair(&sideA, &peerSideA);
    arp::front::MemoryByteTransport::pair(&sideB, &peerSideB);
    arp::protocol::test::ModbusSimPeer peerA(1);
    arp::protocol::test::ModbusSimPeer peerB(1);
    bool silentA = false;
    int requestsA = 0;
    int requestsB = 0;
    QObject::connect(&peerSideA, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requestsA;
        if (silentA) {
            return;
        }
        QByteArray reply;
        peerA.replyRtu(bytes, &reply);
        if (!reply.isEmpty()) {
            peerSideA.write(reply);
        }
    });
    QObject::connect(&peerSideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requestsB;
        QByteArray reply;
        peerB.replyRtu(bytes, &reply);
        if (!reply.isEmpty()) {
            peerSideB.write(reply);
        }
    });

    // 只认本次启动之后的新值，避免把第一阶段留下的断面当成本阶段的结果。
    arp::rtdb::AnalogValue startValue = arp::rtdb::AnalogValue();
    db.readYc(kAnalogSignal, &startValue);
    const qint64 startTag = startValue.CURRENTTIMETAG;

    arp::front::RtdbSink sink(&db);
    arp::front::ModbusRtuPortChannel channel(config, &sink);
    channel.setTransports(&sideA, &sideB);
    sideA.open();
    peerSideA.open();
    sideB.open();
    peerSideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kSerialCheckName, error);
        return false;
    }

    // 1. 两侧都连上后，数据更新。
    const auto fresh = [&db, startTag]() {
        arp::rtdb::AnalogValue analog;
        arp::rtdb::DigitalValue digital;
        return db.readYc(kAnalogSignal, &analog) && analog.CURRENTTIMETAG > startTag
            && analog.REALVALUE == 100.0 && db.readYx(kDigitalSignal, &digital) && digital.REALVALUE == 1.0;
    };
    if (!pumpUntil(fresh, kWaitMs)) {
        return fail("双串口：两侧连上后数据没有更新");
    }

    // 2. A 侧对端静默并断开：会话切到 B 侧，数据继续经 B 侧更新。
    arp::rtdb::AnalogValue before = arp::rtdb::AnalogValue();
    db.readYc(kAnalogSignal, &before);
    const int requestsBBefore = requestsB;
    silentA = true;
    sideA.close();
    const auto switched = [&db, &before, &requestsB, requestsBBefore]() {
        arp::rtdb::AnalogValue now;
        return requestsB > requestsBBefore && db.readYc(kAnalogSignal, &now)
            && now.CURRENTTIMETAG > before.CURRENTTIMETAG;
    };
    if (!pumpUntil(switched, kWaitMs)) {
        arp::front::writeErrorLine(kSerialCheckName,
                                   QStringLiteral("双串口：A 侧断开后数据没有经 B 侧更新（A 侧请求 %1 次，B 侧请求 %2 次）")
                                       .arg(requestsA)
                                       .arg(requestsB));
        return false;
    }
    channel.stop();
    arp::front::writeStdout(QStringLiteral("serial dual: side A up then closed, data continues on side B (A requests %1, B requests %2)\n")
                                .arg(requestsA)
                                .arg(requestsB));
    return true;
}

bool runBlockDecodeCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::front::PortConfig cfg = rtuPortConfig();
    cfg.points.clear();
    cfg.modbusDigitalFunction = arp::protocol::ModbusReadCoils;           // FC01
    cfg.modbusAnalogFunction = arp::protocol::ModbusReadInputRegisters;   // FC04
    cfg.modbusBlockRead = true;

    // 连续 3 个输入寄存器：0 为 INT16(-123)，1..2 为低字在前 FLOAT32(36.75)，应合并为单条 quantity=3 块读。
    arp::front::PointBinding pInt16;
    pInt16.role = arp::protocol::RoleAnalog;
    pInt16.pointId = 0;
    pInt16.signalId = 5101;
    pInt16.modbusDataType = arp::front::ModbusDataType::Int16;
    cfg.points.append(pInt16);

    arp::front::PointBinding pFloat32;
    pFloat32.role = arp::protocol::RoleAnalog;
    pFloat32.pointId = 1;
    pFloat32.signalId = 5102;
    pFloat32.modbusDataType = arp::front::ModbusDataType::Float32;
    pFloat32.modbusWordSwap = 1;  // 低字在前（CD AB）
    cfg.points.append(pFloat32);

    // 连续 2 个线圈：10、11，应合并为单条 FC01 quantity=2 块读。
    arp::front::PointBinding pCoil0;
    pCoil0.role = arp::protocol::RoleDigital;
    pCoil0.pointId = 10;
    pCoil0.signalId = 4101;
    cfg.points.append(pCoil0);
    arp::front::PointBinding pCoil1;
    pCoil1.role = arp::protocol::RoleDigital;
    pCoil1.pointId = 11;
    pCoil1.signalId = 4102;
    cfg.points.append(pCoil1);

    // COMM-11 回归：FC04 寄存器型 Legacy 遥信（20、21）块读必须从 message.registers 解码，不得误读空 coils。
    arp::front::PointBinding pRegDig0;
    pRegDig0.role = arp::protocol::RoleDigital;
    pRegDig0.pointId = 20;
    pRegDig0.signalId = 4103;
    pRegDig0.modbusFunction = arp::protocol::ModbusReadInputRegisters;
    cfg.points.append(pRegDig0);
    arp::front::PointBinding pRegDig1;
    pRegDig1.role = arp::protocol::RoleDigital;
    pRegDig1.pointId = 21;
    pRegDig1.signalId = 4104;
    pRegDig1.modbusFunction = arp::protocol::ModbusReadInputRegisters;
    cfg.points.append(pRegDig1);

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);

    bool sawRegBlock3 = false;
    bool sawCoilBlock2 = false;
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        arp::protocol::ModbusMessage req;
        if (arp::protocol::ModbusRtuSession::decodeFrame(bytes, false, 0, &req)
            != arp::protocol::SessionOk) {
            return;
        }
        arp::protocol::ModbusMessage resp;
        resp.isResponse = true;
        resp.slaveAddress = req.slaveAddress;
        resp.function = req.function;
        resp.channel = req.channel;
        resp.quantity = req.quantity;
        if (req.function == arp::protocol::ModbusReadInputRegisters && req.channel == 0
            && req.quantity == 3) {
            sawRegBlock3 = true;
            const quint16 r0 = static_cast<quint16>(static_cast<qint16>(-123));
            const float fv = 36.75f;
            quint32 raw = 0;
            std::memcpy(&raw, &fv, sizeof(raw));
            const quint16 hi = static_cast<quint16>((raw >> 16) & 0xFFFF);
            const quint16 lo = static_cast<quint16>(raw & 0xFFFF);
            // 低字在前：reg[1]=lo, reg[2]=hi
            resp.registers << r0 << lo << hi;
        } else if (req.function == arp::protocol::ModbusReadCoils && req.channel == 10
                   && req.quantity == 2) {
            sawCoilBlock2 = true;
            resp.coils << static_cast<quint8>(1) << static_cast<quint8>(0);
        } else if (req.function == arp::protocol::ModbusReadInputRegisters && req.channel == 20
                   && req.quantity == 2) {
            resp.registers << static_cast<quint16>(1) << static_cast<quint16>(0);
        } else {
            resp.exception = true;
            resp.exceptionCode = 2;
        }
        QByteArray out;
        if (arp::protocol::ModbusRtuSession::encodeResponse(resp, &out)
            == arp::protocol::SessionOk) {
            sideB.write(out);
        }
    });

    arp::front::RtdbSink sink(&db);
    arp::front::ModbusRtuPortChannel channel(cfg, &sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kSerialCheckName, error);
        return false;
    }
    const bool ok = pumpUntil(
        [&]() {
            arp::rtdb::AnalogValue a0 = arp::rtdb::AnalogValue::empty();
            arp::rtdb::AnalogValue a1 = arp::rtdb::AnalogValue::empty();
            arp::rtdb::DigitalValue d0 = arp::rtdb::DigitalValue::empty();
            arp::rtdb::DigitalValue d1 = arp::rtdb::DigitalValue::empty();
            arp::rtdb::DigitalValue d2 = arp::rtdb::DigitalValue::empty();
            arp::rtdb::DigitalValue d3 = arp::rtdb::DigitalValue::empty();
            return sawRegBlock3 && sawCoilBlock2 && db.readYc(5101, &a0) && db.readYc(5102, &a1)
                   && db.readYx(4101, &d0) && db.readYx(4102, &d1)
                   && db.readYx(4103, &d2) && db.readYx(4104, &d3)
                   && a0.STATUS == 0 && a1.STATUS == 0 && d0.STATUS == 0 && d1.STATUS == 0
                   && d2.STATUS == 0 && d3.STATUS == 0
                   && a0.REALVALUE == -123.0 && std::fabs(a1.REALVALUE - 36.75) < 1e-4
                   && d0.REALVALUE == 1.0 && d1.REALVALUE == 0.0
                   && d2.REALVALUE == 1.0 && d3.REALVALUE == 0.0;
        },
        kWaitMs);
    channel.stop();
    if (!ok) {
        return fail("Modbus 连续块读（FC01/FC04 + INT16/FLOAT32 字序交换）失败");
    }
    arp::front::writeStdout(
        QStringLiteral("serial block: FC04 qty=3 (INT16=-123, swapped FLOAT32=36.75) & FC01 qty=2 passed\n"));
    return true;
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kSerialCheckName, "用法：arp_front_serial_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    if (!runDualCheck()) {
        return 1;
    }
    if (!runBlockDecodeCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front serial check (Modbus RTU over memory transport, timeout, rebuild, dual serial switch and block read)\n"));
    return 0;
}
