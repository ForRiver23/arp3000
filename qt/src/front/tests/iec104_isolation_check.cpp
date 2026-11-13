// arp_front_iec104_isolation_check：IEC 104 隔离方式与周期召唤自检。
// 本进程建进程内实时库，用一个转发中继模拟链路（本机回环，端口都用 0）：
//   1. 无隔离：主站（GIPERIOD、CIPERIOD、CSPERIOD 都配 1 秒）经中继连调度转发子站，中继按类型数主站发出的
//      总召、电能召唤、对时，各自按周期到达；数据照常镜像。
//   2. 正向隔离：中继当隔离装置，只放行发送方到接收方的字节，反方向的应用层报文全部丢弃。子站作为客户端只发，
//      主站作为服务端只收（t1、t3 都配得很短）：核对连上即送全数据、按 GIPERIOD 周期送、变化和 SOE（本机时基）
//      到达；主站一个字节也没发出，发送方没有重连，主站没有重建会话；数据停止后主站在 ONEWAYTIMEOUT 后报
//      通信中断，数据恢复后自动恢复。
// 全部通过返回 0。

#include "arp/front/testing/check_config.h"

#include "arp/core/text.h"
#include "arp/front/iec104_forward_channel.h"
#include "arp/front/iec104_port_channel.h"
#include "arp/front/port_config.h"
#include "arp/front/rtdb_sink.h"
#include "arp/front/tcp_server_transport.h"
#include "arp/protocol/iec104_session.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QElapsedTimer>
#include <QtCore/QEventLoop>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <functional>

namespace {

const char kIsolationCheckName[] = "arp_front_iec104_isolation_check";
const int kWaitMs = 8000;
const int kPointCount = 20;
const int kSoeIoa = 100;
const qint64 kSourceDigitalBase = 10000;
const qint64 kSourceAnalogBase = 20000;
const qint64 kMirrorDigitalBase = 30000;
const qint64 kMirrorAnalogBase = 40000;

bool pumpUntil(const std::function<bool()>& done, int timeoutMs)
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

void pumpFor(int ms)
{
    pumpUntil([]() { return false; }, ms);
}

bool fail(const QString& step)
{
    arp::front::writeErrorLine(kIsolationCheckName, step);
    return false;
}

// 一条被中继的链路：入口一侧（发起连接的一方）到出口一侧（被连的一方）。入口到出口的字节照转并按类型计数；
// 出口回来的字节在 dropReverse 时丢弃（模拟正向隔离装置），只记字节数。paused 时入口的字节也丢弃（模拟断流）。
class Relay {
public:
    Relay(quint16 targetPort, bool dropReverse)
        : m_server(),
          m_in(nullptr),
          m_out(nullptr),
          m_targetPort(targetPort),
          m_dropReverse(dropReverse),
          m_paused(false),
          m_connections(0),
          m_reverseBytes(0),
          m_parser(arp::protocol::ProtocolName())
    {
        arp::protocol::CommPortLink port = arp::front::checkPortFor(1, 104);
        m_parser.setCommPort(port);
        m_parser.setCommonAddress(1);
        m_parser.setDirection(arp::protocol::Iec104ReceiveOnly);
        m_server.listen(QHostAddress::LocalHost, 0);
        QObject::connect(&m_server, &QTcpServer::newConnection, [this]() { accept(); });
    }

    quint16 port() const
    {
        return m_server.serverPort();
    }

    void setPaused(bool paused)
    {
        m_paused = paused;
    }

    int connections() const
    {
        return m_connections;
    }

    qint64 reverseBytes() const
    {
        return m_reverseBytes;
    }

    // 入口一侧发出的 I 帧里，类型与传送原因相符的个数。
    int count(int typeId, int cot) const
    {
        int n = 0;
        for (int i = 0; i < m_seen.size(); ++i) {
            n += m_seen.at(i).first == typeId && m_seen.at(i).second == cot ? 1 : 0;
        }
        return n;
    }

private:
    void accept()
    {
        QTcpSocket* in = m_server.nextPendingConnection();
        ++m_connections;
        m_in = in;
        m_out = new QTcpSocket(in);
        m_out->connectToHost(QHostAddress::LocalHost, m_targetPort);
        QObject::connect(in, &QTcpSocket::readyRead, [this, in]() {
            const QByteArray bytes = in->readAll();
            if (m_paused || in != m_in) {
                return;
            }
            m_out->write(bytes);
            m_parser.feed(bytes, QDateTime::currentMSecsSinceEpoch());
            arp::protocol::Iec104Apdu apdu;
            while (m_parser.takeApdu(&apdu)) {
                if (apdu.format == arp::protocol::Iec104FormatI) {
                    m_seen.append(qMakePair(apdu.typeId, static_cast<int>(apdu.cot)));
                }
            }
        });
        QTcpSocket* out = m_out;
        QObject::connect(out, &QTcpSocket::readyRead, [this, in, out]() {
            const QByteArray bytes = out->readAll();
            m_reverseBytes += bytes.size();
            if (!m_dropReverse) {
                in->write(bytes);
            }
        });
    }

    QTcpServer m_server;
    QTcpSocket* m_in;
    QTcpSocket* m_out;
    quint16 m_targetPort;
    bool m_dropReverse;
    bool m_paused;
    int m_connections;
    qint64 m_reverseBytes;
    arp::protocol::Iec104Session m_parser;
    QVector<QPair<int, int> > m_seen;
};

void addPoints(arp::front::PortConfig* config, qint64 digitalBase, qint64 analogBase)
{
    for (int i = 1; i <= kPointCount; ++i) {
        arp::front::PointBinding digital;
        digital.role = arp::protocol::RoleDigital;
        digital.pointId = i;
        digital.signalId = digitalBase + i;
        config->points.append(digital);
        arp::front::PointBinding analog;
        analog.role = arp::protocol::RoleAnalog;
        analog.pointId = 1000 + i;
        analog.signalId = analogBase + 1000 + i;
        config->points.append(analog);
    }
    arp::front::PointBinding soe;
    soe.role = arp::protocol::RoleDigital;
    soe.pointId = kSoeIoa;
    soe.signalId = digitalBase + kSoeIoa;
    soe.soeTransfer = digitalBase == kSourceDigitalBase;
    config->points.append(soe);
}

arp::front::PortConfig slaveConfig(arp::front::Isolation isolation, quint16 port)
{
    arp::front::PortConfig config;
    config.port = arp::front::checkPortFor(port, 104);
    config.commonAddress = 1;
    config.kind = arp::front::PortKind::Iec104;
    config.iec104.isolation = isolation;
    config.iec104.giPeriodSec = 1;
    config.iec104.cp56Local = isolation == arp::front::Isolation::Forward;
    // t1、t3 配得很短：单向链路上它们不该起作用。
    config.timeout.ackTimeoutMs = 300;
    config.timeout.idleTimeoutMs = 300;
    addPoints(&config, kSourceDigitalBase, kSourceAnalogBase);
    return config;
}

arp::front::PortConfig masterConfig(arp::front::Isolation isolation, quint16 port)
{
    arp::front::PortConfig config = slaveConfig(isolation, port);
    config.port.PORTID = 7;
    config.iec104.ciPeriodSec = 1;
    config.iec104.csPeriodSec = 1;
    config.iec104.oneWayTimeoutSec = 1;
    config.points.clear();
    addPoints(&config, kMirrorDigitalBase, kMirrorAnalogBase);
    return config;
}

bool writeSources(arp::rtdb::RtdbMng& db, double analogOffset)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 1; i <= kPointCount; ++i) {
        arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
        digital.YXSIGNALID = kSourceDigitalBase + i;
        digital.REALVALUE = i % 2;
        digital.CURRENTTIMETAG = now;
        arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
        analog.YCSIGNALID = kSourceAnalogBase + 1000 + i;
        analog.REALVALUE = i + analogOffset;
        analog.CURRENTTIMETAG = now;
        if (db.writeYx(digital) != arp::rtdb::kOk || db.writeYc(analog) != arp::rtdb::kOk) {
            return false;
        }
    }
    return true;
}

bool mirrored(arp::rtdb::RtdbMng& db, double analogOffset)
{
    arp::rtdb::AnalogValue drainYc;
    while (db.popYc(&drainYc)) {
    }
    arp::rtdb::DigitalValue drainYx;
    while (db.popYx(&drainYx)) {
    }
    for (int i = 1; i <= kPointCount; ++i) {
        arp::rtdb::DigitalValue digital = arp::rtdb::DigitalValue();
        arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
        if (!db.readYx(kMirrorDigitalBase + i, &digital) || digital.REALVALUE != i % 2
            || !db.readYc(kMirrorAnalogBase + 1000 + i, &analog)
            || analog.REALVALUE != i + analogOffset) {
            return false;
        }
    }
    return true;
}

bool runDuplex(arp::rtdb::RtdbMng& db)
{
    if (!writeSources(db, 0.5)) {
        return fail(QStringLiteral("写源断面失败"));
    }
    arp::front::Iec104ForwardChannel slave(slaveConfig(arp::front::Isolation::None, 0), &db);
    QString error;
    if (!slave.start(&error)) {
        return fail(error);
    }
    Relay relay(slave.listenPort(), false);
    arp::front::RtdbSink sink(&db);
    arp::front::Iec104PortChannel master(masterConfig(arp::front::Isolation::None, relay.port()),
                                         &sink);
    if (!master.start(&error)) {
        return fail(error);
    }
    if (!pumpUntil([&db]() { return mirrored(db, 0.5); }, kWaitMs)) {
        return fail(QStringLiteral("无隔离：主站断面与子站不一致"));
    }
    pumpFor(3300);
    const int gi = relay.count(arp::protocol::C_IC_NA_1, 6);
    const int ci = relay.count(arp::protocol::C_CI_NA_1, 6);
    const int cs = relay.count(arp::protocol::C_CS_NA_1, 6);
    if (gi < 3 || ci < 3 || cs < 3) {
        return fail(
            QStringLiteral("无隔离：周期召唤不足（总召 %1、电能召唤 %2、对时 %3，各应至少 3）")
                .arg(gi)
                .arg(ci)
                .arg(cs));
    }
    arp::front::writeStdout(
        QStringLiteral("isolation none: periodic GI %1, CI %2, CS %3 in about 4 s\n")
            .arg(gi)
            .arg(ci)
            .arg(cs));
    master.stop();
    slave.stop();
    return true;
}

bool runForward(arp::rtdb::RtdbMng& db)
{
    if (!writeSources(db, 0.25)) {
        return fail(QStringLiteral("写源断面失败"));
    }
    arp::front::RtdbSink sink(&db);
    arp::front::TcpServerTransport* listener = new arp::front::TcpServerTransport();
    arp::front::Iec104PortChannel master(masterConfig(arp::front::Isolation::Forward, 0), &sink);
    listener->setParent(&master);
    master.setTransports(listener, nullptr);
    QString error;
    if (!master.start(&error)) {
        return fail(error);
    }
    Relay relay(listener->listenPort(), true);
    arp::front::Iec104ForwardChannel slave(
        slaveConfig(arp::front::Isolation::Forward, relay.port()), &db);
    if (!slave.start(&error)) {
        return fail(error);
    }
    if (!pumpUntil([&db]() { return mirrored(db, 0.25); }, kWaitMs)) {
        return fail(QStringLiteral("正向隔离：连上后的全数据没有到达主站"));
    }
    const int roundsBefore = relay.count(arp::protocol::C_IC_NA_1, 10);
    pumpFor(3300);
    const int rounds = relay.count(arp::protocol::C_IC_NA_1, 10) - roundsBefore;
    if (rounds < 3) {
        return fail(QStringLiteral("正向隔离：周期全数据不足（%1 轮，应至少 3）").arg(rounds));
    }

    // 变化与 SOE（本机时基）。
    if (!writeSources(db, 3.0) || !pumpUntil([&db]() { return mirrored(db, 3.0); }, kWaitMs)) {
        return fail(QStringLiteral("正向隔离：变化没有到达主站"));
    }
    const qint64 tag = QDateTime::currentMSecsSinceEpoch() - 4321;
    arp::rtdb::SoeValue soe = arp::rtdb::SoeValue();
    soe.YXSIGNALID = kSourceDigitalBase + kSoeIoa;
    soe.REALVALUE = 1.0;
    soe.CURRENTTIMETAG = tag;
    db.writeSoe(soe);
    const bool soeArrived = pumpUntil(
        [&db, tag]() {
            arp::rtdb::SoeValue got;
            while (db.popSoe(&got)) {
                if (got.YXSIGNALID == kMirrorDigitalBase + kSoeIoa && got.CURRENTTIMETAG == tag) {
                    return true;
                }
            }
            return false;
        },
        kWaitMs);
    if (!soeArrived) {
        return fail(QStringLiteral("正向隔离：SOE 没有带原时标到达主站"));
    }
    if (relay.reverseBytes() != 0 || relay.connections() != 1 || master.rebuildCount() != 0
        || master.linkState() != arp::protocol::LinkStateUp) {
        return fail(QStringLiteral(
                        "正向隔离：主站发出 %1 字节、发送方连接 %2 次、主站重建 %3 次、链路状态 %4")
                        .arg(relay.reverseBytes())
                        .arg(relay.connections())
                        .arg(master.rebuildCount())
                        .arg(master.linkState()));
    }
    arp::front::writeStdout(
        QStringLiteral("isolation forward: %1 periodic rounds, change and SOE arrived, receiver "
                       "sent 0 bytes, no reconnect and no rebuild\n")
            .arg(rounds));

    // 断流：ONEWAYTIMEOUT（1 秒）后主站报通信中断，不重建；恢复后链路回到已连接。
    relay.setPaused(true);
    if (!pumpUntil([&master]() { return master.linkState() == arp::protocol::LinkStateDown; },
                   kWaitMs)) {
        return fail(QStringLiteral("正向隔离：断流后主站没有报通信中断"));
    }
    relay.setPaused(false);
    if (!pumpUntil([&master]() { return master.linkState() == arp::protocol::LinkStateUp; },
                   kWaitMs)
        || master.rebuildCount() != 0) {
        return fail(QStringLiteral("正向隔离：恢复数据后主站链路没有恢复，或重建了会话"));
    }
    arp::front::writeStdout(
        QStringLiteral("isolation forward: data stall reported as down, recovered without "
                       "rebuild\n"));
    slave.stop();
    master.stop();
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    int exitCode = 0;
    if (!arp::front::parseCheckArguments(
            kIsolationCheckName, "用法：arp_front_iec104_isolation_check [选项]", &exitCode)) {
        return exitCode;
    }
    arp::rtdb::RtdbMng& db = arp::rtdb::RtdbMng::instance();
    arp::rtdb::Capacity capacity;
    capacity.analogPoints = 256;
    capacity.digitalPoints = 256;
    capacity.ycQueue = 8192;
    capacity.yxQueue = 8192;
    capacity.soeQueue = 256;
    capacity.commandQueue = 64;
    capacity.controlResultQueue = 64;
    if (db.open(capacity) != arp::rtdb::kOk) {
        arp::front::writeErrorLine(kIsolationCheckName, QStringLiteral("无法在进程内建实时库"));
        return 1;
    }
    if (!runDuplex(db) || !runForward(db)) {
        return 1;
    }
    arp::front::writeStdout(
        QStringLiteral("PASS: IEC 104 isolation and periodic interrogation check\n"));
    return 0;
}
