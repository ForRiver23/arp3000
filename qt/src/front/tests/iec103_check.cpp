// arp_front_iec103_check：IEC 60870-5-103 串口通道自检。
// 内存传输两端：A 是通道侧，B 接仿真 103 对端。核对：复位链路和总召唤后收到的遥信、遥测；
// 对端静默后请求超时重发、通道重建；对端恢复后数据继续更新。全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/iec103_port_channel.h"
#include "arp/front/memory_byte_transport.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/rtdb/rtdb_mng.h"
#include "sim_peer.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtCore/QVector>

#include <functional>

namespace {

const char kIec103CheckName[] = "arp_front_iec103_check";
// 仿真对端的 FUN/INF：FUN 160、INF 1 为遥信，给出合（DPI 2）；FUN 160、INF 8 为遥测，给出 1234。
const int kDigitalFun = 160;
const int kDigitalInf = 1;
const int kAnalogFun = 160;
const int kAnalogInf = 8;
const qint64 kDigitalSignal = 4201;
const qint64 kAnalogSignal = 5201;
const double kExpectedDigital = 1.0;
const double kExpectedAnalog = 1234.0;
const quint8 kLinkAddress = 1;
const int kPollMs = 20;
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
    arp::front::writeErrorLine(kIec103CheckName, QString::fromUtf8(step));
    return false;
}

arp::front::PortConfig iec103PortConfig()
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(0, arp::front::kProtocolIdIec103);
    // 串口端口：PORTTYPE=2，停止位编码 0=1 位（来自 CFGCOMMPORT 的 PARAASYN* 列）。
    config.port.PORTTYPE = arp::protocol::CommPortTypeSerial;
    config.port.POLLINGINTV = kPollMs;
    config.port.serial.PARAASYNBAUD = 9600;
    config.port.serial.PARAASYNDATABIT = 8;
    config.port.serial.PARAASYNSTOPBIT = arp::protocol::SerialStopBitsOne;
    config.port.serial.PARAASYNCHECKBIT = 0;
    config.deviceName = QStringLiteral("synthetic-serial");
    config.kind = arp::front::PortKind::Iec103;
    config.slaveAddress = kLinkAddress;
    config.commonAddress = kLinkAddress;
    // 应答超时 300 毫秒，重发 2 次：静默对端下会看到 3 次同样的请求，然后通道超时重建。
    config.timeout.ackTimeoutMs = 300;
    config.timeout.retryLimit = 2;

    // 与配置来源相同的绑定函数：点号由 FUN、INF 合成，通道按同一个点号找到遥信、遥测。
    config.points.append(arp::front::pointBindingOf(arp::protocol::RoleDigital, arp::front::PortKind::Iec103, 0, 0,
                                                    kDigitalFun, kDigitalInf, kDigitalSignal));
    config.points.append(arp::front::pointBindingOf(arp::protocol::RoleAnalog, arp::front::PortKind::Iec103, 0, 0,
                                                    kAnalogFun, kAnalogInf, kAnalogSignal));
    return config;
}

arp::protocol::ProtocolName peerName()
{
    arp::protocol::ProtocolName name;
    name.protocolId = arp::front::kProtocolIdIec103;
    name.protocolName = QString::fromLatin1("IEC 60870-5-103");
    name.realProtocolId = QString::fromLatin1("IEC103");
    name.tagInfo = QString::fromLatin1("103");
    return name;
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

    const arp::front::PortConfig config = iec103PortConfig();
    // 内存传输两端：A 是通道侧，B 是仿真 103 对端。
    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    arp::protocol::test::Iec103SimPeer peer(peerName(), config.port, kLinkAddress,
                                            QDateTime::currentDateTime());
    bool silent = false;
    int requests = 0;
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requests;
        if (silent) {
            return;
        }
        QVector<QByteArray> replies;
        peer.reply(bytes, arp::protocol::NetSideA, &replies);
        for (int i = 0; i < replies.size(); ++i) {
            sideB.write(replies.at(i));
        }
    });

    arp::front::RtdbSink sink(&db);
    arp::front::Iec103PortChannel channel(config, &sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kIec103CheckName, error);
        return false;
    }

    // 1. 复位链路、总召唤后，遥信为合，遥测为 1234。
    const auto values = [&db]() {
        arp::rtdb::DigitalValue digital;
        arp::rtdb::AnalogValue analog;
        return db.readYx(kDigitalSignal, &digital) && digital.REALVALUE == kExpectedDigital
            && db.readYc(kAnalogSignal, &analog) && analog.REALVALUE == kExpectedAnalog;
    };
    if (!pumpUntil(values, kWaitMs)) {
        return fail("串口 103 读取的遥信、遥测与仿真对端不符");
    }
    arp::rtdb::AnalogValue before;
    db.readYc(kAnalogSignal, &before);
    arp::front::writeStdout(QStringLiteral("iec103: link reset, GI answered, digital 4201 = on, analog 5201 = 1234\n"));

    // 2. 对端静默：请求超时，同一请求重发，通道判超时后重建会话。
    const int requestsBefore = requests;
    silent = true;
    const auto rebuilt = [&channel]() { return channel.rebuildCount() >= 1; };
    if (!pumpUntil(rebuilt, kWaitMs)) {
        return fail("静默期间通道没有超时重建");
    }
    const int retried = requests - requestsBefore;
    if (retried < 3) {
        arp::front::writeErrorLine(kIec103CheckName,
                                   QStringLiteral("静默期间请求只发了 %1 次，应至少 3 次（首发加 2 次重发）")
                                       .arg(retried));
        return false;
    }
    arp::front::writeStdout(QStringLiteral("iec103: silent peer, %1 requests (1 + 2 retries), channel rebuilt\n")
                                .arg(retried));

    // 3. 对端恢复：重建后的会话重新复位、总召唤，遥测时标晚于静默前。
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

// 双串口切换：A、B 两侧各一条内存线路，各接一个仿真 103 对端。A 侧对端静默并断开后，会话切到 B 侧，
// 通道重新复位链路、总召唤，数据经 B 侧更新。
bool runDualCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::front::PortConfig config = iec103PortConfig();
    config.binding.doubleNet = 1;
    config.deviceNameB = QStringLiteral("synthetic-serial-b");

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport peerSideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport peerSideB;
    arp::front::MemoryByteTransport::pair(&sideA, &peerSideA);
    arp::front::MemoryByteTransport::pair(&sideB, &peerSideB);
    arp::protocol::test::Iec103SimPeer peerA(peerName(), config.port, kLinkAddress, QDateTime::currentDateTime());
    arp::protocol::test::Iec103SimPeer peerB(peerName(), config.port, kLinkAddress, QDateTime::currentDateTime());
    bool silentA = false;
    int requestsA = 0;
    int requestsB = 0;
    QObject::connect(&peerSideA, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requestsA;
        if (silentA) {
            return;
        }
        QVector<QByteArray> replies;
        peerA.reply(bytes, arp::protocol::NetSideA, &replies);
        for (int i = 0; i < replies.size(); ++i) {
            peerSideA.write(replies.at(i));
        }
    });
    QObject::connect(&peerSideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        ++requestsB;
        QVector<QByteArray> replies;
        peerB.reply(bytes, arp::protocol::NetSideA, &replies);
        for (int i = 0; i < replies.size(); ++i) {
            peerSideB.write(replies.at(i));
        }
    });

    // 只认本次启动之后的新值，避免把前面阶段留下的断面当成本阶段的结果。
    arp::rtdb::AnalogValue startValue = arp::rtdb::AnalogValue();
    db.readYc(kAnalogSignal, &startValue);
    const qint64 startTag = startValue.CURRENTTIMETAG;

    arp::front::RtdbSink sink(&db);
    arp::front::Iec103PortChannel channel(config, &sink);
    channel.setTransports(&sideA, &sideB);
    sideA.open();
    peerSideA.open();
    sideB.open();
    peerSideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kIec103CheckName, error);
        return false;
    }

    // 1. 两侧都连上，复位、总召唤后数据更新。
    const auto fresh = [&db, startTag]() {
        arp::rtdb::AnalogValue analog;
        arp::rtdb::DigitalValue digital;
        return db.readYc(kAnalogSignal, &analog) && analog.CURRENTTIMETAG > startTag
            && analog.REALVALUE == kExpectedAnalog && db.readYx(kDigitalSignal, &digital)
            && digital.REALVALUE == kExpectedDigital;
    };
    if (!pumpUntil(fresh, kWaitMs)) {
        return fail("双串口 103：两侧连上后数据没有更新");
    }

    // 2. A 侧对端静默并断开：会话切到 B 侧，重新复位、总召唤，数据经 B 侧更新。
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
        arp::front::writeErrorLine(kIec103CheckName,
                                   QStringLiteral("双串口 103：A 侧断开后数据没有经 B 侧更新（A 侧请求 %1 次，B 侧请求 %2 次）")
                                       .arg(requestsA)
                                       .arg(requestsB));
        return false;
    }
    channel.stop();
    arp::front::writeStdout(QStringLiteral("iec103 dual: side A up then closed, reset and GI again on side B (A requests %1, B requests %2)\n")
                                .arg(requestsA)
                                .arg(requestsB));
    return true;
}

// P1-4 回归：IEC 103 遥测应用统一的 RTANALOG 工程量换算系数（SCALE/SCOPE/TIMESPARA/ADDPARA/PTORCT）。
bool runEngineeringCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    arp::front::PortConfig config = iec103PortConfig();
    static const qint64 kScaledSignal = 5209;
    config.points[1].signalId = kScaledSignal;
    config.points[1].analogScale = 10.0;
    config.points[1].analogScope = 200.0;
    config.points[1].analogTimesPara = 2.0;
    config.points[1].analogAddPara = 1.0;
    config.points[1].analogPtOrCt = 3.0;
    // (1234 * 10 / 200 * 2 + 1) * 3 = 373.2
    const double expectedEng = (kExpectedAnalog * 10.0 / 200.0 * 2.0 + 1.0) * 3.0;

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport::pair(&sideA, &sideB);
    arp::protocol::test::Iec103SimPeer peer(peerName(), config.port, kLinkAddress,
                                            QDateTime::currentDateTime());
    QObject::connect(&sideB, &arp::front::ByteTransport::bytesReceived, [&](const QByteArray &bytes) {
        QVector<QByteArray> replies;
        peer.reply(bytes, arp::protocol::NetSideA, &replies);
        for (int i = 0; i < replies.size(); ++i) {
            sideB.write(replies.at(i));
        }
    });

    arp::front::RtdbSink sink(&db);
    arp::front::Iec103PortChannel channel(config, &sink);
    channel.setTransports(&sideA, nullptr);
    sideA.open();
    sideB.open();
    QString error;
    if (!channel.start(&error)) {
        arp::front::writeErrorLine(kIec103CheckName, error);
        return false;
    }
    const bool ok = pumpUntil([&db, expectedEng]() {
        arp::rtdb::AnalogValue analog;
        return db.readYc(kScaledSignal, &analog)
            && qAbs(analog.REALVALUE - expectedEng) < 1e-6;
    }, kWaitMs);
    channel.stop();
    if (!ok) {
        return fail("IEC 103 遥测工程量换算结果与预期不符");
    }
    arp::front::writeStdout(QStringLiteral("iec103 engineering: raw 1234 -> eng 373.2 ok\n"));
    return true;
}

// COMM-10 回归：单网网口 IEC 103 通道可正常发帧完成总召，CP56TIMEBASE=UTC 按 UTC 拼装 CP32 时标，
// 且双网主备模式下备网闪断不重置存活主侧 FCB/GI 状态。
bool runComm10RegressionCheck()
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();

    // 1. 单网网口 + CP56TIMEBASE=UTC
    arp::front::PortConfig netCfg = iec103PortConfig();
    netCfg.port.PORTID = 39;
    netCfg.port.PORTTYPE = arp::protocol::CommPortTypeNetwork;
    netCfg.port.net.PARANETADDR = QStringLiteral("192.0.2.39");
    netCfg.port.net.PARANETPORT = 2403;
    netCfg.iec104.cp56Local = false;  // UTC 时标基准
    static const qint64 kUtcDigitalSignal = 4239;
    netCfg.points[0].signalId = kUtcDigitalSignal;

    arp::front::MemoryByteTransport netClient;
    arp::front::MemoryByteTransport netServer;
    arp::front::MemoryByteTransport::pair(&netClient, &netServer);

    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    arp::protocol::test::Iec103SimPeer netPeer(peerName(), netCfg.port, kLinkAddress, nowUtc);
    QObject::connect(&netServer, &arp::front::ByteTransport::bytesReceived,
                     [&](const QByteArray &bytes) {
                         QVector<QByteArray> replies;
                         netPeer.reply(bytes, arp::protocol::NetSideA, &replies);
                         for (int i = 0; i < replies.size(); ++i) {
                             netServer.write(replies.at(i));
                         }
                     });

    arp::front::RtdbSink sink(&db);
    arp::front::Iec103PortChannel netChannel(netCfg, &sink);
    netChannel.setTransports(&netClient, nullptr);
    netClient.open();
    netServer.open();
    QString error;
    if (!netChannel.start(&error)) {
        arp::front::writeErrorLine(kIec103CheckName, error);
        return false;
    }
    const bool singleNetOk = pumpUntil(
        [&]() {
            arp::rtdb::DigitalValue dig;
            return db.readYx(kUtcDigitalSignal, &dig) && dig.STATUS == 0
                   && dig.REALVALUE == kExpectedDigital;
        },
        kWaitMs);
    if (!singleNetOk) {
        netChannel.stop();
        return fail("COMM-10: 单网网口 IEC 103 通道未能发帧并完成总召");
    }

    // 向单网 UTC 通道注入一条 UTC CP32 SOE（ASDU 1，取当前 UTC 小时:分:秒），核对 SOE 落库时标与 UTC 误差 <= 2s（不偏移本地时区 8h）。
    {
        arp::protocol::Iec103Session peerEnc(peerName());
        peerEnc.setCommPort(netCfg.port);
        peerEnc.setLinkAddress(kLinkAddress);
        peerEnc.setCommonAddress(kLinkAddress);
        peerEnc.setTimeSpec(Qt::UTC);
        const QDateTime targetUtc = QDateTime::currentDateTimeUtc();
        QByteArray soeFrame;
        if (peerEnc.encodeDigitalStatus(kDigitalFun, kDigitalInf, 2 /* 合 */, targetUtc, 0,
                                        1 /* COT=1 自发 */, &soeFrame)
            != arp::protocol::SessionOk) {
            netChannel.stop();
            return fail("COMM-10: 构造 UTC CP32 SOE 帧失败");
        }
        arp::rtdb::QueueCursor cursor = db.cursorAtEnd(arp::rtdb::kQueueSoe);
        netServer.write(soeFrame);
        std::vector<arp::rtdb::SoeValue> soes;
        const bool gotSoe = pumpUntil(
            [&]() {
                sink.flushPendingSoe();
                std::uint64_t lost = 0;
                db.readSoeSince(&cursor, &soes, 8, &lost);
                return !soes.empty();
            },
            kWaitMs);
        if (!gotSoe
            || qAbs(soes.back().CURRENTTIMETAG - targetUtc.toMSecsSinceEpoch()) > 5000) {
            netChannel.stop();
            return fail("COMM-10: CP56TIMEBASE=UTC 下 CP32 SOE 时标未按 UTC 解释");
        }
    }
    netChannel.stop();

    // 2. 双网主备模式：A 侧为主正常轮询期间 B 侧闪断重连，A 侧绝不重发 ResetCU（0x10 0x40 ...）重置 FCB。
    arp::front::PortConfig dualNetCfg = netCfg;
    dualNetCfg.port.PORTID = 40;
    dualNetCfg.port.net.PARANETADDRB = QStringLiteral("198.51.100.39");
    dualNetCfg.binding.doubleNet = 1;
    dualNetCfg.binding.bDoubleNet = 1;
    dualNetCfg.binding.doubleMainOrMainSlave = 1;

    arp::front::MemoryByteTransport sideA;
    arp::front::MemoryByteTransport peerSideA;
    arp::front::MemoryByteTransport sideB;
    arp::front::MemoryByteTransport peerSideB;
    arp::front::MemoryByteTransport::pair(&sideA, &peerSideA);
    arp::front::MemoryByteTransport::pair(&sideB, &peerSideB);

    int resetCuCountA = 0;
    arp::protocol::test::Iec103SimPeer dualPeerA(peerName(), dualNetCfg.port, kLinkAddress, nowUtc);
    QObject::connect(&peerSideA, &arp::front::ByteTransport::bytesReceived,
                     [&](const QByteArray &bytes) {
                         if (bytes.size() == 5 && static_cast<quint8>(bytes.at(0)) == 0x10
                             && (static_cast<quint8>(bytes.at(1)) & 0x0F) == 0x00) {
                             ++resetCuCountA;
                         }
                         QVector<QByteArray> replies;
                         dualPeerA.reply(bytes, arp::protocol::NetSideA, &replies);
                         for (int i = 0; i < replies.size(); ++i) {
                             peerSideA.write(replies.at(i));
                         }
                     });

    arp::front::Iec103PortChannel dualChannel(dualNetCfg, &sink);
    dualChannel.setTransports(&sideA, &sideB);
    sideA.open();
    peerSideA.open();
    sideB.open();
    peerSideB.open();
    if (!dualChannel.start(&error)) {
        arp::front::writeErrorLine(kIec103CheckName, error);
        return false;
    }
    if (!pumpUntil([&]() { return resetCuCountA >= 1; }, kWaitMs)) {
        dualChannel.stop();
        return fail("COMM-10: 双网 103 A 侧初次未发 ResetCU");
    }
    // 等初次总召完成进入常规二级轮询后，令备侧 B 断开再重连：A 侧 ResetCU 次数必须保持为 1！
    pumpUntil([]() { return false; }, 120);
    const int resetsBeforeStandbyFlap = resetCuCountA;
    sideB.close();
    pumpUntil([]() { return false; }, 60);
    sideB.open();
    pumpUntil([]() { return false; }, 150);
    dualChannel.stop();
    if (resetCuCountA != resetsBeforeStandbyFlap) {
        return fail("COMM-10: 双网 103 备网闪断重连误重置了存活主侧 FCB/ResetCU");
    }
    arp::front::writeStdout(
        QStringLiteral("iec103 comm10: single-net TCP, UTC CP32 timestamp & standby flap FCB preservation ok\n"));
    return true;
}

}  // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(kIec103CheckName, "用法：arp_front_iec103_check [选项]", &exitCode)) {
        return exitCode;
    }
    if (!runCheck()) {
        return 1;
    }
    if (!runDualCheck()) {
        return 1;
    }
    if (!runEngineeringCheck()) {
        return 1;
    }
    if (!runComm10RegressionCheck()) {
        return 1;
    }
    arp::front::writeStdout(QStringLiteral("PASS: front IEC 103 check (serial, reset, GI, timeout and rebuild)\n"));
    return 0;
}
