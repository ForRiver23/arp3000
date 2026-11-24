#include "standby_pair_node.h"

#include "arp/dbsync/sync_engine.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStringList>
#include <QThread>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <vector>

namespace arp {
namespace standby {
namespace {

const char kHeartbeatTag[] = "HB";
const qint64 kHeartbeatPeriodMs = 200;
const qint64 kDefaultStartWaitMs = 2000;
const qint64 kCardPollPeriodMs = 200;
const int kHeartbeatTimeoutMs = 1000;
// 附着 arp_rtdbmng 建的段时最多等这么久。
const qint64 kAttachWaitMs = 20000;
// 同步计数在状态文件里至少每秒刷新一次，自检据此算带宽。
const qint64 kStatusPeriodMs = 1000;
// 改库同步判角色时两条记录的 NODEID，只在本节点内区分本机与对端。
const qint64 kModifyLocalNodeId = 1;
const qint64 kModifyPeerNodeId = 2;

RtNodeInfo makeNode(int prop, const QString &name, int card1, int card2, bool dualNet)
{
    RtNodeInfo node;
    node.hostSlaveProp = prop;
    node.mainSlaveStatus = NumberField::of(MainSlaveStatusUnknown);
    node.nodeStatus = NumberField::of(NodeStatusOnline);
    node.card1Status = NumberField::of(card1);
    node.card2Status = NumberField::of(card2);
    node.bDoubleNet = NumberField::of(dualNet ? DoubleNetDual : DoubleNetSingle);
    node.doubleMainOrMainSlave = NumberField::of(RedundancyMainSlave);
    node.nodeName = name;
    node.nodeIp1 = QStringLiteral("token-1");
    node.nodeIp2 = dualNet ? QStringLiteral("token-2") : QString();
    return node;
}

RtUnitInfo makeUnit(int mainInsect, int slaveInsect, bool dualNet)
{
    RtUnitInfo unit;
    unit.doubleNet = NumberField::of(dualNet ? DoubleNetDual : DoubleNetSingle);
    unit.ipA = QStringLiteral("token-ipa");
    unit.ipB = dualNet ? QStringLiteral("token-ipb") : QString();
    unit.portA = NumberField::of(4001);
    unit.portB = NumberField::of(4002);
    unit.aChannelUsingYxId = NumberField::of(9101);
    unit.bChannelUsingYxId = NumberField::of(9102);
    unit.mainPortInsectId = NumberField::of(mainInsect);
    unit.slavePortInsectId = NumberField::of(slaveInsect);
    return unit;
}

CfgCommPort makePort(int portInsect, int slaveInsect, bool dualNet)
{
    CfgCommPort port;
    port.mainSlave = NumberField::of(CommMainSlaveMain);
    port.portInsectId = portInsect;
    port.slavePortInsectId = NumberField::of(slaveInsect);
    port.boundNet = NumberField::of(dualNet ? BoundNetUnbound : BoundNetA);
    port.paraNetAddr = QStringLiteral("token-pa");
    port.paraNetAddrB = dualNet ? QStringLiteral("token-pb") : QString();
    return port;
}

SysInfoTable dualSys(const QString &masterName, bool dualNet)
{
    SysInfoTable sys;
    sys.serverMode = ServerModeDual;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    sys.netMode = NumberField::of(dualNet ? NetModeDual : NetModeSingle);
    sys.defaultMainServer = masterName;
    sys.aNetYxId = NumberField::of(8101);
    sys.bNetYxId = NumberField::of(8102);
    return sys;
}

bool needsInterfaceCheck(const QString &addressText)
{
    const QString trimmed = addressText.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QHostAddress address;
    if (!address.setAddress(trimmed)) {
        return true;
    }
    return !address.isLoopback();
}

bool interfaceOnline(const QList<QNetworkInterface> &interfaces, const QString &addressText)
{
    const QString trimmed = addressText.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    QHostAddress target;
    if (!target.setAddress(trimmed)) {
        return false;
    }
    if (target.isLoopback()) {
        return true;
    }
    const QNetworkInterface::InterfaceFlags required
        = QNetworkInterface::IsUp | QNetworkInterface::IsRunning;
    for (int i = 0; i < interfaces.size(); ++i) {
        const QNetworkInterface &iface = interfaces.at(i);
        if ((iface.flags() & required) != required) {
            continue;
        }
        const QList<QNetworkAddressEntry> entries = iface.addressEntries();
        for (int j = 0; j < entries.size(); ++j) {
            if (entries.at(j).ip().isEqual(target, QHostAddress::ConvertV4MappedToIPv4)) {
                return true;
            }
        }
    }
    return false;
}

// 回环平面的地址。地址只在这里用 Qt 的常量生成，仓库里不写 IP 字面量。
// 产品程序收到 SIGTERM、SIGINT、Windows 的 SIGBREAK（arp_launcher 停进程、控制台 Ctrl+C）时置位，
// 主循环看到后正常收尾。
volatile std::sig_atomic_t g_stopSignal = 0;

void onStopSignal(int) { g_stopSignal = 1; }

/* 一个平面的地址：没给地址时用本机回环（自检在一台机器上起两个节点）。 */
netbus::PlaneAddress planeAddress(const QString &localAddress, int localPort,
                                  const QString &peerAddress, int peerPort)
{
    const QString loopback = QHostAddress(QHostAddress::LocalHost).toString();
    netbus::PlaneAddress address;
    address.configured = true;
    address.localAddress = localAddress.isEmpty() ? loopback : localAddress;
    address.localPort = localPort;
    address.peerAddress = peerAddress.isEmpty() ? loopback : peerAddress;
    address.peerPort = peerPort;
    return address;
}

std::vector<qint64> sequentialIds(int points)
{
    std::vector<qint64> ids;
    for (int i = 1; i <= points; ++i) {
        ids.push_back(i);
    }
    return ids;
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
    , m_sync()
    , m_modifyServer()
    , m_modify(&m_modifyServer)
    , m_modifyStore()
    , m_nodeInfoDb()
    , m_modifyDb()
    , m_eventDb()
    , m_events()
    , m_relay()
    , m_rolesResolved(false)
    , m_localPrimary(false)
    , m_lastCommitError()
    , m_nodeInfo()
    , m_lastPeerHeartbeatMs(-1)
    , m_peerCard1(CardStatusOffline)
    , m_peerCard2(CardStatusOffline)
    , m_syncRole(RoleUnknown)
    , m_lastStatusMs(-kStatusPeriodMs)
    , m_localInfo()
    , m_peerInfo()
    , m_started(false)
    , m_peerSeen(false)
    , m_lastHeartbeatMs(-kHeartbeatPeriodMs)
    , m_lastStatusKey()
    , m_card1(CardStatusOnline)
    , m_card2(options.planeB ? CardStatusOnline : CardStatusOffline)
    , m_lastCardPollMs(-kCardPollPeriodMs)
    , m_nicUpA(true)
    , m_nicUpB(options.planeB)
    , m_cutA(false)
    , m_cutB(false)
    , m_stopRequested(false)
    , m_commandCursor()
    , m_publishedRole(-1)
{
}

PairNodeOptions StandbyPairNode::optionsFromArguments(const QStringList &arguments)
{
    PairNodeOptions options;
    // 该入口仅供自检子进程解析参数使用，允许接收自检控制命令。
    options.allowTestCommands = true;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString &name = arguments.at(i);
        if (name == QLatin1String("--attach")) {
            options.attachRealtime = true;
            continue;
        }
        if (i + 1 >= arguments.size()) {
            break;
        }
        const QString &value = arguments.at(i + 1);
        if (name == QLatin1String("--instance")) {
            options.instance = value;
        } else if (name == QLatin1String("--name")) {
            options.nodeName = value;
        } else if (name == QLatin1String("--master-name")) {
            options.masterNodeName = value;
        } else if (name == QLatin1String("--host-prop")) {
            options.hostSlaveProp = value.toInt();
        } else if (name == QLatin1String("--peer-prop")) {
            options.peerHostSlaveProp = value.toInt();
        } else if (name == QLatin1String("--port-local-a")) {
            options.localPortA = value.toInt();
        } else if (name == QLatin1String("--port-peer-a")) {
            options.peerPortA = value.toInt();
        } else if (name == QLatin1String("--port-local-b")) {
            options.localPortB = value.toInt();
        } else if (name == QLatin1String("--port-peer-b")) {
            options.peerPortB = value.toInt();
        } else if (name == QLatin1String("--points")) {
            options.points = value.toInt();
        } else if (name == QLatin1String("--status-file")) {
            options.statusFile = value;
        } else if (name == QLatin1String("--db-config")) {
            options.dbConfig = value;
        } else if (name == QLatin1String("--peer-name")) {
            options.peerName = value;
        } else if (name == QLatin1String("--bus-name")) {
            options.busName = value;
        } else if (name == QLatin1String("--start-wait-ms")) {
            const qint64 waitMs = value.toLongLong();
            if (waitMs > 0) {
                options.startWaitMs = waitMs;
            }
        } else {
            continue;
        }
        i += 1;
    }
    return options;
}

StandbyPairNode::~StandbyPairNode()
{
    m_bus.stopTransport();
    rtdb::RtdbMng::instance().close();
}

bool StandbyPairNode::setupRealtime()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const std::string instance = m_options.instance.toStdString();
    bool ok = false;
    if (m_options.attachRealtime) {
        // 产品部署：段由 arp_rtdbmng 建，节点与 scada 一起附着。宿主可能还在启动，等一会儿。
        QElapsedTimer clock;
        clock.start();
        while (!ok && g_stopSignal == 0 && clock.elapsed() < kAttachWaitMs) {
            const rtdb::WriteStatus status = realtime.attachShared(instance);
            ok = status == rtdb::kOk;
            if (!ok) {
                if (status == rtdb::kBadLayout) {
                    break;
                }
                QThread::msleep(100);
            }
        }
    } else {
        ok = realtime.createShared(instance, nodeCapacity(m_options.points)) == rtdb::kOk;
    }
    if (ok) {
        m_commandCursor = realtime.cursorAtEnd(rtdb::kQueueCommand);
    }
    return ok;
}

void StandbyPairNode::setupMachine()
{
    const QString peerName = m_options.peerName.trimmed().isEmpty()
                                 ? QStringLiteral("peer")
                                 : m_options.peerName.trimmed();
    const int initialCard2 = m_options.planeB ? CardStatusOnline : CardStatusOffline;
    m_localInfo = makeNode(m_options.hostSlaveProp, m_options.nodeName,
                           CardStatusOnline, initialCard2, m_options.planeB);
    m_peerInfo = makeNode(m_options.peerHostSlaveProp, peerName,
                          CardStatusOnline, initialCard2, m_options.planeB);
    m_machine.setHeartbeatTimeoutMs(kHeartbeatTimeoutMs);
    m_machine.setSysInfo(dualSys(m_options.masterNodeName, m_options.planeB));
    m_machine.setLocalNode(m_localInfo);
    m_machine.setPeerNode(m_peerInfo);
    m_machine.setLocalCommPort(makePort(1, 2, m_options.planeB));
    m_machine.setPeerCommPort(makePort(2, 1, m_options.planeB));
    m_machine.setLocalUnit(makeUnit(1, 2, m_options.planeB));
    m_machine.setPeerUnit(makeUnit(2, 1, m_options.planeB));
}

bool StandbyPairNode::startNetwork()
{
    netbus::TransportParams params;
    params.planes[0] = planeAddress(m_options.localAddressA, m_options.localPortA,
                                    m_options.peerAddressA, m_options.peerPortA);
    if (m_options.planeB) {
        params.planes[1] = planeAddress(m_options.localAddressB, m_options.localPortB,
                                        m_options.peerAddressB, m_options.peerPortB);
    } else if (!m_bus.setLayout(netbus::kNetLayoutSingleA)) {
        return false;
    }
    params.heartbeatMs = 200;
    // 任一平面的端口绑不上时 netbus 整体拒绝启动：不带传输运行的节点收不到心跳，
    // 会自己升主，所以这里必须让调用方知道。
    return m_bus.registerProcess(m_options.busName, netbus::kBusTcp)
        && m_bus.startTransport(params);
}

void StandbyPairNode::updateCards(qint64 nowMs)
{
    // 网卡状态只看本机的网卡，不看对端是否可达。对端死掉时本机的平面也会断，那不是本机网卡故障。
    // 现场地址按系统网卡 UP+RUNNING 定期检测；回环或空地址视为在线，配合自检的切断命令模拟故障。
    const bool checkA = needsInterfaceCheck(m_options.localAddressA);
    const bool checkB = m_options.planeB && needsInterfaceCheck(m_options.localAddressB);
    if ((checkA || checkB) && nowMs - m_lastCardPollMs >= kCardPollPeriodMs) {
        m_lastCardPollMs = nowMs;
        const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
        m_nicUpA = !checkA || interfaceOnline(interfaces, m_options.localAddressA);
        m_nicUpB = m_options.planeB
                   && (!checkB || interfaceOnline(interfaces, m_options.localAddressB));
    }
    const int card1 = (!m_cutA && m_nicUpA) ? CardStatusOnline : CardStatusOffline;
    const int card2
        = (m_options.planeB && !m_cutB && m_nicUpB) ? CardStatusOnline : CardStatusOffline;
    if (card1 == m_card1 && card2 == m_card2) {
        return;
    }
    m_card1 = card1;
    m_card2 = card2;
    m_localInfo.card1Status = NumberField::of(card1);
    m_localInfo.card2Status = NumberField::of(card2);
    m_machine.setLocalNode(m_localInfo);
}

void StandbyPairNode::handleCommands(qint64 nowMs)
{
    if (!m_options.allowTestCommands) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    std::vector<rtdb::CommandValue> commands;
    std::uint64_t lost = 0;
    realtime.readCommandSince(&m_commandCursor, &commands, 64, &lost);
    if (!m_options.attachRealtime) {
        // 自己建的段没有 scada 取命令，读过的取掉，免得队列满。
        rtdb::CommandValue drained;
        while (realtime.popCommand(&drained)) {
        }
    }
    for (const rtdb::CommandValue &command : commands) {
        if (command.controlStep != kNodeCommandStep) {
            continue;
        }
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
        case PairCommandDropSyncFrames:
            m_sync.dropNextFrames(5);
            break;
        case PairCommandCommitTestModify:
            commitTestModify(command, nowMs);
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
    const QString &name = m_options.busName;
    m_bus.send(name, name, netbus::kBusTcp, netbus::NodeEndpoint::fieldNamePlaceholder(),
               text.toLatin1());
}

void StandbyPairNode::receiveMessages(qint64 nowMs)
{
    const QString &name = m_options.busName;
    netbus::Message message;
    while (m_bus.receive(name, netbus::kBusTcp, &message)) {
        const QByteArray &payload = message.payload;
        if (payload.startsWith(kHeartbeatTag)) {
            const QStringList parts = QString::fromLatin1(payload).split(QLatin1Char(' '));
            if (parts.size() >= 4) {
                m_peerCard1 = parts.at(2).toInt();
                m_peerCard2 = parts.at(3).toInt();
                m_peerInfo.card1Status = NumberField::of(m_peerCard1);
                m_peerInfo.card2Status = NumberField::of(m_peerCard2);
                m_machine.setPeerNode(m_peerInfo);
            }
            m_lastPeerHeartbeatMs = nowMs;
            m_machine.markHeartbeat(MachineSidePeer, nowMs);
            m_peerSeen = true;
        } else if (ImageSync::isSyncMessage(payload)) {
            m_sync.handleMessage(payload, m_syncRole == RoleMaster, nowMs, &m_bus, name);
        } else if (ModifySync::isModifyMessage(payload)) {
            m_modify.handleMessage(payload, nowMs, &m_bus, name);
        } else if (EventSync::isEventMessage(payload)) {
            m_events.handleMessage(payload, nowMs, &m_bus, name);
        } else if (StateRelay::isRelayMessage(payload)) {
            m_relay.handleMessage(payload);
        }
    }
}

void StandbyPairNode::writeNodeInfo(qint64 nowMs)
{
    if (!m_started || !m_nodeInfo.enabled()) {
        return;
    }
    NodeInfoState local;
    local.mainSlaveStatus = m_machine.suggestedMainSlaveStatus(MachineSideLocal);
    local.nodeStatus = kNodeStatusOnline;
    local.card1Status = m_card1;
    local.card2Status = m_card2;
    // 对端：心跳超时就记离线，运行主备记未定，网卡按最后一次心跳报的。
    const bool alive = peerAlive(nowMs);
    NodeInfoState peer;
    peer.mainSlaveStatus
        = alive ? m_machine.suggestedMainSlaveStatus(MachineSidePeer) : kMainSlaveStatusUnknown;
    peer.nodeStatus = alive ? kNodeStatusOnline : kNodeStatusOffline;
    peer.card1Status = alive ? m_peerCard1 : CardStatusOffline;
    peer.card2Status = alive ? m_peerCard2 : CardStatusOffline;
    m_nodeInfo.update(m_options.nodeName, local, m_options.peerName, peer, nowMs);
}

bool StandbyPairNode::peerAlive(qint64 nowMs) const
{
    return m_lastPeerHeartbeatMs >= 0 && nowMs - m_lastPeerHeartbeatMs <= kHeartbeatTimeoutMs;
}

void StandbyPairNode::updateModifyRoles(qint64 nowMs)
{
    // 改库同步按 dbsync 的规则判角色：本机与对端各一条记录，MAINSLAVESTATUS 取与写回 RTNODEINFO
    // 相同的值（对端心跳超时记未定），HOSTSLAVEPROP 取配置。NODEID 只在本节点内区分两条记录。
    QVector<dbsync::NodeRoleRecord> nodes(2);
    nodes[0].nodeId = kModifyLocalNodeId;
    nodes[0].hostSlaveProp = m_options.hostSlaveProp;
    nodes[0].mainSlaveStatus = dbsync::OptInt::of(
        m_started ? m_machine.suggestedMainSlaveStatus(MachineSideLocal) : kMainSlaveStatusUnknown);
    nodes[1].nodeId = kModifyPeerNodeId;
    nodes[1].hostSlaveProp = m_options.peerHostSlaveProp;
    nodes[1].mainSlaveStatus = dbsync::OptInt::of(
        m_started && peerAlive(nowMs) ? m_machine.suggestedMainSlaveStatus(MachineSidePeer)
                                      : kMainSlaveStatusUnknown);
    m_modify.setRoles(nodes, kModifyLocalNodeId);
    const dbsync::RoleDecision decision = dbsync::resolveNodeRoles(nodes);
    m_rolesResolved = decision.ok && !decision.standbyNodeIds.isEmpty();
    m_localPrimary = m_rolesResolved && decision.primaryNodeId == kModifyLocalNodeId;
}

void StandbyPairNode::commitTestModify(const rtdb::CommandValue &command, qint64 nowMs)
{
    const int items = std::max(1, std::min(500, static_cast<int>(command.SETTINGVALUE)));
    const int chars = std::max(0, std::min(1024, static_cast<int>(command.OPERTYPE)));
    const qint64 batchNo = static_cast<qint64>(m_modify.stats().commits) + 1;
    dbmodify::OnlineModifyBatch batch;
    batch.modifyContent = dbmodify::Nullable<QString>::from(
        QStringLiteral("selftest batch %1").arg(batchNo));
    batch.saveHistory = 1;
    batch.modifyUser = QStringLiteral("selftest");
    batch.saveUser = QStringLiteral("selftest");
    batch.indexType = 1;
    for (int i = 0; i < items; ++i) {
        dbmodify::OnlineModifyItem item;
        item.tableType = 1;
        item.tableId = 1;
        item.recordId = i + 1;
        item.modifyType = 2;
        item.dbType = 1;
        item.contentBefore = dbmodify::Nullable<QString>::from(QStringLiteral("0"));
        if (chars > 0) {
            item.contentAfter = dbmodify::Nullable<QString>::from(
                QString(chars, QLatin1Char(static_cast<char>('a' + (batchNo + i) % 26))));
        }
        batch.items.push_back(item);
    }
    const dbmodify::CommitResult result = commitModify(batch, nowMs);
    m_lastCommitError = result.ok ? QString() : result.message;
}

dbmodify::CommitResult StandbyPairNode::commitModify(const dbmodify::OnlineModifyBatch &batch,
                                                     qint64 nowMs)
{
    if (!m_modifyStore.ready()) {
        return dbmodify::CommitResult::failure(QStringLiteral("改库日志还没从库里装入"));
    }
    return m_modify.commit(batch, nowMs, &m_bus, m_options.busName);
}

void StandbyPairNode::publishRole()
{
    const int role
        = m_machine.localRole() == RoleMaster ? rtdb::NodeRoleMaster : rtdb::NodeRoleStandby;
    if (role == m_publishedRole) {
        return;
    }
    if (rtdb::RtdbMng::instance().setNodeRole(role) == rtdb::kOk) {
        m_publishedRole = role;
    }
}

void StandbyPairNode::followRole()
{
    // 断面同步跟着判定结果走：本机为主就开一个新纪元发增量，否则当备机收。
    const int role = static_cast<int>(m_machine.localRole());
    const int syncRole = role == RoleMaster ? RoleMaster : RoleStandby;
    if (syncRole == m_syncRole) {
        return;
    }
    m_syncRole = syncRole;
    if (syncRole == RoleMaster) {
        quint64 epoch = 0;
        while (epoch == 0) {
            epoch = QRandomGenerator::global()->generate64();
        }
        m_sync.becomeMaster(epoch);
    } else {
        m_sync.becomeStandby();
    }
}

void StandbyPairNode::writeStatus(qint64 nowMs)
{
    // 角色或网卡变化时立即重写，否则每秒刷新一次同步计数。
    const QString key = QStringLiteral("%1 %2 %3 %4 %5 %6")
                            .arg(static_cast<int>(m_machine.localRole()))
                            .arg(static_cast<int>(m_machine.peerRole()))
                            .arg(m_card1)
                            .arg(m_card2)
                            .arg(m_machine.switchRecords().size())
                            .arg(m_started ? 1 : 0)
                          + QStringLiteral(" %1 %2 %3 %4 %5 %6 %7 %8 %9")
                                .arg(m_events.stats().localMax[0])
                                .arg(m_events.stats().acksApplied)
                                .arg(m_relay.stats().holdChanges)
                                .arg(m_modifyStore.persistedVersion())
                                .arg(m_modify.stats().version)
                                .arg(m_modify.stats().peerVersion)
                                .arg(m_modify.stats().checkedVersion)
                                .arg(m_modify.stats().channelEqual)
                                .arg(m_modify.stats().applyErrors);
    if (key == m_lastStatusKey && nowMs - m_lastStatusMs < kStatusPeriodMs) {
        return;
    }
    m_lastStatusKey = key;
    m_lastStatusMs = nowMs;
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
    status[QStringLiteral("nodeInfoWrites")] = m_nodeInfo.writes();
    status[QStringLiteral("nodeInfoFailures")] = m_nodeInfo.failures();
    // 断面同步计数（64 位计数按字符串写，JSON 的数值是双精度）。
    const ImageSyncStats &sync = m_sync.stats();
    QJsonObject syncObject;
    syncObject[QStringLiteral("epoch")] = QString::number(sync.epoch);
    syncObject[QStringLiteral("framesSent")] = QString::number(sync.framesSent);
    syncObject[QStringLiteral("bytesSent")] = QString::number(sync.bytesSent);
    syncObject[QStringLiteral("deltaRecords")] = QString::number(sync.deltaRecords);
    syncObject[QStringLiteral("checkFrames")] = QString::number(sync.checkFrames);
    syncObject[QStringLiteral("resentFrames")] = QString::number(sync.resentFrames);
    syncObject[QStringLiteral("fullPasses")] = QString::number(sync.fullPasses);
    syncObject[QStringLiteral("ackedSeq")] = QString::number(sync.ackedSeq);
    syncObject[QStringLiteral("framesApplied")] = QString::number(sync.framesApplied);
    syncObject[QStringLiteral("recordsApplied")] = QString::number(sync.recordsApplied);
    syncObject[QStringLiteral("duplicateFrames")] = QString::number(sync.duplicateFrames);
    syncObject[QStringLiteral("gapRequests")] = QString::number(sync.gapRequests);
    syncObject[QStringLiteral("jumps")] = QString::number(sync.jumps);
    syncObject[QStringLiteral("corrections")] = QString::number(sync.corrections);
    syncObject[QStringLiteral("appliedSeq")] = QString::number(sync.appliedSeq);
    syncObject[QStringLiteral("epochsSeen")] = QString::number(sync.epochsSeen);
    syncObject[QStringLiteral("scans")] = QString::number(sync.scans);
    syncObject[QStringLiteral("scanTotalUs")] = QString::number(sync.scanTotalUs);
    syncObject[QStringLiteral("scanMaxUs")] = QString::number(sync.scanMaxUs);
    const netbus::LinkCounters a = m_bus.linkCounters(netbus::kBusTcp, netbus::kNetA);
    const netbus::LinkCounters b = m_bus.linkCounters(netbus::kBusTcp, netbus::kNetB);
    syncObject[QStringLiteral("busReceivedA")] = QString::number(a.received);
    syncObject[QStringLiteral("busReceivedB")] = QString::number(b.received);
    syncObject[QStringLiteral("busDuplicatesA")] = QString::number(a.duplicates);
    syncObject[QStringLiteral("busDuplicatesB")] = QString::number(b.duplicates);
    status[QStringLiteral("sync")] = syncObject;
    const ModifySyncStats &modify = m_modify.stats();
    QJsonObject modifyObject;
    modifyObject[QStringLiteral("version")] = QString::number(modify.version);
    modifyObject[QStringLiteral("peerVersion")] = QString::number(modify.peerVersion);
    modifyObject[QStringLiteral("commits")] = QString::number(modify.commits);
    modifyObject[QStringLiteral("snapshotsSent")] = QString::number(modify.snapshotsSent);
    modifyObject[QStringLiteral("chunksSent")] = QString::number(modify.chunksSent);
    modifyObject[QStringLiteral("bytesSent")] = QString::number(modify.bytesSent);
    modifyObject[QStringLiteral("snapshotsApplied")] = QString::number(modify.snapshotsApplied);
    modifyObject[QStringLiteral("versionsApplied")] = QString::number(modify.versionsApplied);
    modifyObject[QStringLiteral("applyErrors")] = QString::number(modify.applyErrors);
    modifyObject[QStringLiteral("checks")] = QString::number(modify.checks);
    modifyObject[QStringLiteral("checkedVersion")] = QString::number(modify.checkedVersion);
    modifyObject[QStringLiteral("channelEqual")] = modify.channelEqual;
    modifyObject[QStringLiteral("rolesReason")] = modify.rolesReason;
    modifyObject[QStringLiteral("lastError")] = modify.lastError;
    modifyObject[QStringLiteral("lastCommitError")] = m_lastCommitError;
    modifyObject[QStringLiteral("storeEnabled")] = m_modifyStore.enabled();
    modifyObject[QStringLiteral("storeReady")] = m_modifyStore.ready();
    modifyObject[QStringLiteral("loadedVersion")] = QString::number(m_modifyStore.loadedVersion());
    modifyObject[QStringLiteral("persistedVersion")]
        = QString::number(m_modifyStore.persistedVersion());
    modifyObject[QStringLiteral("storeWrites")] = m_modifyStore.writes();
    modifyObject[QStringLiteral("storeRuntimeLoads")] = m_modifyStore.runtimeLoads();
    modifyObject[QStringLiteral("storeFailures")] = m_modifyStore.failures();
    modifyObject[QStringLiteral("storeLastFlushUs")]
        = QString::number(m_modifyStore.lastFlushUs());
    modifyObject[QStringLiteral("storeError")] = m_modifyStore.lastError();
    status[QStringLiteral("modify")] = modifyObject;
    const EventSyncStats &events = m_events.stats();
    QJsonObject eventsObject;
    QJsonArray localMax;
    QJsonArray peerMax;
    for (int t = 0; t < kEventTableCount; ++t) {
        localMax.append(QString::number(events.localMax[t]));
        peerMax.append(QString::number(events.peerMax[t]));
    }
    eventsObject[QStringLiteral("localMax")] = localMax;
    eventsObject[QStringLiteral("peerMax")] = peerMax;
    eventsObject[QStringLiteral("rowsSent")] = QString::number(events.rowsSent);
    eventsObject[QStringLiteral("rowsInserted")] = QString::number(events.rowsInserted);
    eventsObject[QStringLiteral("rowsSkipped")] = QString::number(events.rowsSkipped);
    eventsObject[QStringLiteral("acksApplied")] = QString::number(events.acksApplied);
    eventsObject[QStringLiteral("failures")] = QString::number(events.failures);
    eventsObject[QStringLiteral("lastError")] = events.lastError;
    status[QStringLiteral("events")] = eventsObject;
    const StateRelayStats &relay = m_relay.stats();
    QJsonObject relayObject;
    relayObject[QStringLiteral("acksForwarded")] = QString::number(relay.acksForwarded);
    relayObject[QStringLiteral("commandsForwarded")] = QString::number(relay.commandsForwarded);
    relayObject[QStringLiteral("manualForwarded")] = QString::number(relay.manualForwarded);
    relayObject[QStringLiteral("requestsInjected")] = QString::number(relay.requestsInjected);
    relayObject[QStringLiteral("holdListsSent")] = QString::number(relay.holdListsSent);
    relayObject[QStringLiteral("holdChanges")] = QString::number(relay.holdChanges);
    relayObject[QStringLiteral("resultsRelayed")] = QString::number(relay.resultsRelayed);
    relayObject[QStringLiteral("resultsInjected")] = QString::number(relay.resultsInjected);
    status[QStringLiteral("relay")] = relayObject;
    status[QStringLiteral("rolesResolved")] = m_rolesResolved;
    QSaveFile file(m_options.statusFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(status).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void StandbyPairNode::stopOnSignals()
{
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
#ifdef SIGBREAK
    // Windows：arp_launcher 停进程发的是 CTRL_BREAK_EVENT，C 运行库把它转成 SIGBREAK。
    std::signal(SIGBREAK, onStopSignal);
#endif
}

int StandbyPairNode::run()
{
    if (!setupRealtime()) {
        std::fprintf(stderr, "%s: cannot create realtime segment\n",
                     QCoreApplication::applicationName().toUtf8().constData());
        return 2;
    }
    setupMachine();
    QString dbError;
    if (!m_nodeInfo.open(&m_nodeInfoDb, m_options.dbConfig, &dbError)) {
        // 库暂时不通不影响主备判定，写回在主循环里隔一秒重试。
        std::fprintf(stderr, "%s: database not available yet: %s\n",
                     QCoreApplication::applicationName().toUtf8().constData(),
                     dbError.toUtf8().constData());
    }
    // 改库日志先从库里装回，再上网络：对端的版本报告到来时本机版本已经是库里的版本。
    m_modifyStore.configure(&m_modifyDb, m_options.dbConfig);
    m_events.configure(&m_eventDb, m_options.dbConfig);
    m_modifyStore.load(&m_modifyServer, 0);
    const bool fromTables = !m_options.analogIds.empty() || !m_options.digitalIds.empty()
                            || !m_options.powerIds.empty();
    const std::vector<qint64> ids = sequentialIds(m_options.points);
    m_sync.setIds(ImageAnalog, fromTables ? m_options.analogIds : ids);
    m_sync.setIds(ImageDigital, fromTables ? m_options.digitalIds : ids);
    m_sync.setIds(ImagePower, fromTables ? m_options.powerIds : ids);
    if (!startNetwork()) {
        std::fprintf(stderr, "%s: cannot open the network planes (ports %d, %d in use?)\n",
                     QCoreApplication::applicationName().toUtf8().constData(), m_options.localPortA,
                     m_options.localPortB);
        return kNodeExitNetworkUnavailable;
    }
    std::printf("%s name=%s\nARP_READY\n", QCoreApplication::applicationName().toUtf8().constData(),
                m_options.nodeName.toUtf8().constData());
    std::fflush(stdout);

    const qint64 startWaitMs
        = m_options.startWaitMs > 0 ? m_options.startWaitMs : kDefaultStartWaitMs;
    QElapsedTimer clock;
    clock.start();
    while (m_options.runForMs == 0 || clock.elapsed() < m_options.runForMs) {
        const qint64 now = clock.elapsed();
        handleCommands(now);
        if (m_stopRequested || g_stopSignal != 0) {
            break;
        }
        updateCards(now);
        if (now - m_lastHeartbeatMs >= kHeartbeatPeriodMs) {
            sendHeartbeat();
            m_lastHeartbeatMs = now;
        }
        receiveMessages(now);
        m_machine.markHeartbeat(MachineSideLocal, now);
        if (!m_started && (m_peerSeen || now >= startWaitMs)) {
            m_machine.start(now);
            m_started = true;
        }
        if (m_started) {
            m_machine.tick(now);
        }
        followRole();
        publishRole();
        updateModifyRoles(now);
        m_modify.tick(now, &m_bus, m_options.busName);
        m_modifyStore.load(&m_modifyServer, now);
        m_modifyStore.flush(m_modifyServer, now);
        m_modifyStore.poll(&m_modifyServer, now);
        m_events.tick(now, m_rolesResolved, &m_bus, m_options.busName);
        m_relay.tick(now, m_rolesResolved, m_localPrimary, &m_bus, m_options.busName);
        writeNodeInfo(now);
        if (m_syncRole == RoleMaster) {
            m_sync.masterTick(now, &m_bus, m_options.busName);
        } else {
            m_sync.standbyTick(now, &m_bus, m_options.busName);
        }
        writeStatus(now);
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    // 节点正常退出：段头角色写回未定，scada 按单机照常工作（节点被强制结束时角色留在最后一次写的值）。
    rtdb::RtdbMng::instance().setNodeRole(rtdb::NodeRoleUnknown);
    return 0;
}

}  // namespace standby
}  // namespace arp
