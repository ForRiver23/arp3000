// arp_front_serial_check：串口通道自检（Modbus RTU）。
// 没有虚拟串口时，用进程内的内存传输代替串口（MemoryByteTransport），另一端接仿真 RTU 对端。
// 核对：读遥测、遥信；对端静默后应答超时、重发、通道重建；对端恢复后数据继续更新。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/modbus_rtu_port_channel.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/rtdb/rtdb_mng.h"
#include "sim_peer.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>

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
    config.port = arp::front::checkPortFor(0, 3);
    // 串口端口：类型 1，串口参数来自 CFGCOMMPORT 的 PARAASYN* 列（这里是合成值）。
    config.port.PORTTYPE = 1;
    config.port.POLLINGINTV = 20;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = 1;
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
    arp::front::writeStdout(QStringLiteral("PASS: front serial check (Modbus RTU over memory transport, timeout and rebuild)\n"));
    return 0;
}
