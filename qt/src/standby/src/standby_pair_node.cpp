#include "standby_pair_node.h"

#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>
#include <QThread>

#include <cstdio>
#include <vector>

namespace arp {
namespace standby {
namespace {

const char kBusName[] = "standby_node";
const char kHeartbeatTag[] = "HB";
const char kSnapshotTag[] = "SN";
const qint64 kHeartbeatPeriodMs = 200;
const qint64 kSyncPeriodMs = 200;
const qint64 kStartWaitMs = 2000;
const int kHeartbeatTimeoutMs = 1000;
// 一帧的正文上限。断面快照超过它时整帧不发，并在标准错误给出原因。
const int kMaxFrameBytes = 59000;

RtNodeInfo makeNode(int prop, const QString &name, int card1, int card2)
{
    RtNodeInfo node;
    node.hostSlaveProp = prop;
    node.mainSlaveStatus = NumberField::of(MainSlaveStatusUnknown);
    node.nodeStatus = NumberField::of(NodeStatusOnline);
    node.card1Status = NumberField::of(card1);
    node.card2Status = NumberField::of(card2);
    node.bDoubleNet = NumberField::of(DoubleNetDual);
    node.doubleMainOrMainSlave = NumberField::of(RedundancyMainSlave);
    node.nodeName = name;
    node.nodeIp1 = QStringLiteral("token-1");
    node.nodeIp2 = QStringLiteral("token-2");
    return node;
}

RtUnitInfo makeUnit(int mainInsect, int slaveInsect)
{
    RtUnitInfo unit;
    unit.doubleNet = NumberField::of(DoubleNetDual);
    unit.ipA = QStringLiteral("token-ipa");
    unit.ipB = QStringLiteral("token-ipb");
    unit.portA = NumberField::of(4001);
    unit.portB = NumberField::of(4002);
    unit.aChannelUsingYxId = NumberField::of(9101);
    unit.bChannelUsingYxId = NumberField::of(9102);
    unit.mainPortInsectId = NumberField::of(mainInsect);
    unit.slavePortInsectId = NumberField::of(slaveInsect);
    return unit;
}

CfgCommPort makePort(int portInsect, int slaveInsect)
{
    CfgCommPort port;
    port.mainSlave = NumberField::of(CommMainSlaveMain);
    port.portInsectId = portInsect;
    port.slavePortInsectId = NumberField::of(slaveInsect);
    port.boundNet = NumberField::of(BoundNetUnbound);
    port.paraNetAddr = QStringLiteral("token-pa");
    port.paraNetAddrB = QStringLiteral("token-pb");
    return port;
}

SysInfoTable dualSys(const QString &masterName)
{
    SysInfoTable sys;
    sys.serverMode = ServerModeDual;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    sys.netMode = NumberField::of(NetModeDual);
    sys.defaultMainServer = masterName;
    sys.aNetYxId = NumberField::of(8101);
    sys.bNetYxId = NumberField::of(8102);
    return sys;
}

// 回环平面的地址。地址只在这里用 Qt 的常量生成，仓库里不写 IP 字面量。
netbus::PlaneAddress loopbackPlane(int localPort, int peerPort)
{
    const QString loopback = QHostAddress(QHostAddress::LocalHost).toString();
    netbus::PlaneAddress address;
    address.configured = true;
    address.localAddress = loopback;
    address.localPort = localPort;
    address.peerAddress = loopback;
    address.peerPort = peerPort;
    return address;
}

rtdb::Capacity nodeCapacity(int points)
{
    rtdb::Capacity capacity;
    capacity.analogPoints = points + 16;
    capacity.digitalPoints = points + 16;
    capacity.powerPoints = points + 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 16;
    capacity.commandQueue = 32;
    capacity.controlResultQueue = 8;
    capacity.controlDownQueue = 8;
    capacity.ackQueue = 8;
    return capacity;
}

}  // namespace

StandbyPairNode::StandbyPairNode(const PairNodeOptions &options)
    : m_options(options)
    , m_machine()
    , m_bus()
    , m_localInfo()
    , m_peerInfo()
    , m_started(false)
    , m_peerSeen(false)
    , m_lastHeartbeatMs(-kHeartbeatPeriodMs)
    , m_lastSyncMs(-kSyncPeriodMs)
    , m_lastStatusKey()
    , m_card1(CardStatusOnline)
    , m_card2(CardStatusOnline)
    , m_cutA(false)
    , m_cutB(false)
    , m_stopRequested(false)
{
}

StandbyPairNode::~StandbyPairNode()
{
    m_bus.stopTransport();
    rtdb::RtdbMng::instance().close();
}

bool StandbyPairNode::setupRealtime()
{
    const rtdb::WriteStatus status = rtdb::RtdbMng::instance().createShared(
        m_options.instance.toStdString(), nodeCapacity(m_options.points));
    return status == rtdb::kOk;
}

void StandbyPairNode::setupMachine()
{
    m_localInfo = makeNode(m_options.hostSlaveProp, m_options.nodeName,
                           CardStatusOnline, CardStatusOnline);
    m_peerInfo = makeNode(m_options.peerHostSlaveProp, QStringLiteral("peer"),
                          CardStatusOnline, CardStatusOnline);
    m_machine.setHeartbeatTimeoutMs(kHeartbeatTimeoutMs);
    m_machine.setSysInfo(dualSys(m_options.masterNodeName));
    m_machine.setLocalNode(m_localInfo);
    m_machine.setPeerNode(m_peerInfo);
    m_machine.setLocalCommPort(makePort(1, 2));
    m_machine.setPeerCommPort(makePort(2, 1));
    m_machine.setLocalUnit(makeUnit(1, 2));
    m_machine.setPeerUnit(makeUnit(2, 1));
}

void StandbyPairNode::startNetwork()
{
    netbus::TransportParams params;
    params.planes[0] = loopbackPlane(m_options.localPortA, m_options.peerPortA);
    params.planes[1] = loopbackPlane(m_options.localPortB, m_options.peerPortB);
    params.heartbeatMs = 200;
    m_bus.registerProcess(QString::fromLatin1(kBusName), netbus::kBusTcp);
    m_bus.startTransport(params);
}

void StandbyPairNode::updateCards()
{
    // 网卡状态只看本机的网卡，不看对端是否可达。对端死掉时本机的平面也会断，那不是本机网卡故障。
    // 切断命令模拟的是本机网卡故障（自检用），所以由命令决定。
    const int card1 = m_cutA ? CardStatusOffline : CardStatusOnline;
    const int card2 = m_cutB ? CardStatusOffline : CardStatusOnline;
    if (card1 == m_card1 && card2 == m_card2) {
        return;
    }
    m_card1 = card1;
    m_card2 = card2;
    m_localInfo.card1Status = NumberField::of(card1);
    m_localInfo.card2Status = NumberField::of(card2);
    m_machine.setLocalNode(m_localInfo);
}

void StandbyPairNode::handleCommands()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    rtdb::CommandValue command;
    while (realtime.popCommand(&command)) {
        switch (static_cast<int>(command.CTRLSIGNALID)) {
        case PairCommandCutA:
            m_cutA = true;
            m_bus.disconnectPlane(netbus::kNetA);
            break;
        case PairCommandConnectA:
            m_cutA = false;
            m_bus.connectPlane(netbus::kNetA);
            break;
        case PairCommandCutB:
            m_cutB = true;
            m_bus.disconnectPlane(netbus::kNetB);
            break;
        case PairCommandConnectB:
            m_cutB = false;
            m_bus.connectPlane(netbus::kNetB);
            break;
        case PairCommandStop:
            m_stopRequested = true;
            break;
        default:
            break;
        }
    }
}

void StandbyPairNode::sendHeartbeat()
{
    // 心跳带上角色和两张网卡的状态，对端据此更新它对本节点的判断。
    const QString text = QStringLiteral("%1 %2 %3 %4")
                             .arg(QLatin1String(kHeartbeatTag))
                             .arg(static_cast<int>(m_machine.localRole()))
                             .arg(m_card1)
                             .arg(m_card2);
    const QString name = QString::fromLatin1(kBusName);
    m_bus.send(name, name, netbus::kBusTcp, netbus::NodeEndpoint::fieldNamePlaceholder(),
               text.toLatin1());
}

void StandbyPairNode::receiveMessages(qint64 nowMs)
{
    const QString name = QString::fromLatin1(kBusName);
    netbus::Message message;
    while (m_bus.receive(name, netbus::kBusTcp, &message)) {
        const QByteArray &payload = message.payload;
        if (payload.startsWith(kHeartbeatTag)) {
            const QStringList parts = QString::fromLatin1(payload).split(QLatin1Char(' '));
            if (parts.size() >= 4) {
                m_peerInfo.card1Status = NumberField::of(parts.at(2).toInt());
                m_peerInfo.card2Status = NumberField::of(parts.at(3).toInt());
                m_machine.setPeerNode(m_peerInfo);
            }
            m_machine.markHeartbeat(MachineSidePeer, nowMs);
            m_peerSeen = true;
        } else if (payload.startsWith(kSnapshotTag)) {
            // 主机发来的断面只在备机上写进本地实时库。
            if (m_machine.localRole() != RoleMaster) {
                applySnapshot(payload.mid(2));
            }
        }
    }
}

void StandbyPairNode::publishSnapshot()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<std::int64_t> ids;
    for (int i = 1; i <= m_options.points; ++i) {
        ids.push_back(static_cast<std::int64_t>(i));
    }
    std::vector<rtdb::AnalogValue> analog;
    std::vector<rtdb::DigitalValue> digital;
    std::vector<rtdb::PowerValue> power;
    std::vector<bool> analogFound;
    std::vector<bool> digitalFound;
    std::vector<bool> powerFound;
    realtime.readYcBatch(ids, &analog, &analogFound);
    realtime.readYxBatch(ids, &digital, &digitalFound);
    realtime.readPowerBatch(ids, &power, &powerFound);

    QByteArray body;
    QDataStream out(&body, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_15);
    qint32 analogCount = 0;
    for (std::size_t i = 0; i < analog.size(); ++i) {
        analogCount += analogFound[i] ? 1 : 0;
    }
    out << analogCount;
    for (std::size_t i = 0; i < analog.size(); ++i) {
        if (analogFound[i]) {
            out << static_cast<qint64>(analog[i].YCSIGNALID) << analog[i].REALVALUE
                << static_cast<qint64>(analog[i].STATUS)
                << static_cast<qint64>(analog[i].CURRENTTIMETAG)
                << static_cast<qint64>(analog[i].BREAKLIMIT);
        }
    }
    qint32 digitalCount = 0;
    for (std::size_t i = 0; i < digital.size(); ++i) {
        digitalCount += digitalFound[i] ? 1 : 0;
    }
    out << digitalCount;
    for (std::size_t i = 0; i < digital.size(); ++i) {
        if (digitalFound[i]) {
            out << static_cast<qint64>(digital[i].YXSIGNALID) << digital[i].REALVALUE
                << static_cast<qint64>(digital[i].STATUS)
                << static_cast<qint64>(digital[i].CURRENTTIMETAG)
                << static_cast<qint64>(digital[i].unacked);
        }
    }
    qint32 powerCount = 0;
    for (std::size_t i = 0; i < power.size(); ++i) {
        powerCount += powerFound[i] ? 1 : 0;
    }
    out << powerCount;
    for (std::size_t i = 0; i < power.size(); ++i) {
        if (powerFound[i]) {
            out << static_cast<qint64>(power[i].YMSIGNALID) << power[i].REALVALUE
                << static_cast<qint64>(power[i].STATUS)
                << static_cast<qint64>(power[i].CURRENTTIMETAG);
        }
    }
    if (body.size() + 2 > kMaxFrameBytes) {
        std::fprintf(stderr, "arp_standby_node: snapshot too large for one frame: %d bytes\n",
                     body.size() + 2);
        return;
    }
    const QString name = QString::fromLatin1(kBusName);
    m_bus.send(name, name, netbus::kBusTcp, netbus::NodeEndpoint::fieldNamePlaceholder(),
               QByteArray(kSnapshotTag) + body);
}

void StandbyPairNode::applySnapshot(const QByteArray &body)
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    QDataStream in(body);
    in.setVersion(QDataStream::Qt_5_15);
    qint32 analogCount = 0;
    in >> analogCount;
    for (qint32 i = 0; i < analogCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        double value = 0;
        qint64 status = 0;
        qint64 time = 0;
        qint64 breakLimit = 0;
        in >> id >> value >> status >> time >> breakLimit;
        rtdb::AnalogValue image;
        image.YCSIGNALID = id;
        image.REALVALUE = value;
        image.STATUS = status;
        image.CURRENTTIMETAG = time;
        image.BREAKLIMIT = breakLimit;
        realtime.updateYcImage(image);
    }
    qint32 digitalCount = 0;
    in >> digitalCount;
    for (qint32 i = 0; i < digitalCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        double value = 0;
        qint64 status = 0;
        qint64 time = 0;
        qint64 unacked = 0;
        in >> id >> value >> status >> time >> unacked;
        rtdb::DigitalValue image;
        image.YXSIGNALID = id;
        image.REALVALUE = value;
        image.STATUS = status;
        image.CURRENTTIMETAG = time;
        image.unacked = unacked;
        realtime.updateYxImage(image);
    }
    qint32 powerCount = 0;
    in >> powerCount;
    for (qint32 i = 0; i < powerCount && in.status() == QDataStream::Ok; ++i) {
        qint64 id = 0;
        double value = 0;
        qint64 status = 0;
        qint64 time = 0;
        in >> id >> value >> status >> time;
        rtdb::PowerValue power;
        power.YMSIGNALID = id;
        power.REALVALUE = value;
        power.STATUS = status;
        power.CURRENTTIMETAG = time;
        realtime.writePower(power);
    }
}

void StandbyPairNode::writeStatus()
{
    // 只在内容变化时重写，文件内容始终是最近一次的角色与网卡状态。
    const QString key = QStringLiteral("%1 %2 %3 %4 %5 %6")
                            .arg(static_cast<int>(m_machine.localRole()))
                            .arg(static_cast<int>(m_machine.peerRole()))
                            .arg(m_card1)
                            .arg(m_card2)
                            .arg(m_machine.switchRecords().size())
                            .arg(m_started ? 1 : 0);
    if (key == m_lastStatusKey) {
        return;
    }
    m_lastStatusKey = key;
    // 只读状态：启动器与人机读这个文件，节点只写不读。
    QJsonObject status;
    status[QStringLiteral("name")] = m_options.nodeName;
    status[QStringLiteral("role")] = static_cast<int>(m_machine.localRole());
    status[QStringLiteral("peerRole")] = static_cast<int>(m_machine.peerRole());
    status[QStringLiteral("localCard1")] = m_card1;
    status[QStringLiteral("localCard2")] = m_card2;
    status[QStringLiteral("switches")] = m_machine.switchRecords().size();
    status[QStringLiteral("started")] = m_started;
    status[QStringLiteral("hostSlaveProp")] = m_options.hostSlaveProp;
    QSaveFile file(m_options.statusFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(status).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

int StandbyPairNode::run()
{
    if (!setupRealtime()) {
        std::fprintf(stderr, "arp_standby_node: cannot create realtime segment\n");
        return 2;
    }
    setupMachine();
    startNetwork();
    std::printf("arp_standby_node name=%s\nARP_READY\n", m_options.nodeName.toUtf8().constData());
    std::fflush(stdout);

    QElapsedTimer clock;
    clock.start();
    while (m_options.runForMs == 0 || clock.elapsed() < m_options.runForMs) {
        const qint64 now = clock.elapsed();
        handleCommands();
        if (m_stopRequested) {
            break;
        }
        updateCards();
        if (now - m_lastHeartbeatMs >= kHeartbeatPeriodMs) {
            sendHeartbeat();
            m_lastHeartbeatMs = now;
        }
        receiveMessages(now);
        m_machine.markHeartbeat(MachineSideLocal, now);
        if (!m_started && (m_peerSeen || now >= kStartWaitMs)) {
            m_machine.start(now);
            m_started = true;
        }
        if (m_started) {
            m_machine.tick(now);
        }
        if (m_started && m_machine.localRole() == RoleMaster
            && now - m_lastSyncMs >= kSyncPeriodMs) {
            publishSnapshot();
            m_lastSyncMs = now;
        }
        writeStatus();
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    return 0;
}

}  // namespace standby
}  // namespace arp
