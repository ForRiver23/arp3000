#include "arp/standby/standby_machine.h"

#include <QCoreApplication>

namespace arp {
namespace standby {

namespace {

const int kMaxSwitchRecords = 256;

bool fieldEquals(const NumberField &field, int expected)
{
    return !field.isNull && field.value == expected;
}

bool listedOnline(const RtNodeInfo &info)
{
    return fieldEquals(info.nodeStatus, NodeStatusOnline);
}

bool cardOnline(const NumberField &card)
{
    return fieldEquals(card, CardStatusOnline);
}

Role roleFromMainSlave(const NumberField &field)
{
    if (fieldEquals(field, MainSlaveStatusMaster)) {
        return RoleMaster;
    }
    if (fieldEquals(field, MainSlaveStatusStandby)) {
        return RoleStandby;
    }
    return RoleUnknown;
}

void noteStyle(const NumberField &field, bool *anyDual, bool *anyBad)
{
    if (field.isNull) {
        return;
    }
    if (field.value == static_cast<int>(RedundancyDualMain)) {
        *anyDual = true;
        return;
    }
    if (field.value != static_cast<int>(RedundancyMainSlave)) {
        *anyBad = true;
    }
}

bool portAllows(const CfgCommPort &port, NetPlane plane)
{
    if (port.boundNet.isNull || port.boundNet.value == static_cast<int>(BoundNetUnbound)) {
        return true;
    }
    if (plane == NetPlaneA) {
        return port.boundNet.value == static_cast<int>(BoundNetA);
    }
    return port.boundNet.value == static_cast<int>(BoundNetB);
}

bool portIsMainDuty(const CfgCommPort &port)
{
    if (port.mainSlave.isNull) {
        return true;
    }
    if (port.mainSlave.value == static_cast<int>(CommMainSlaveUnset)) {
        return true;
    }
    return port.mainSlave.value == static_cast<int>(CommMainSlaveMain);
}

bool textSet(const QString &text)
{
    return !text.isEmpty();
}

} // namespace

StandbyMachine::StandbyMachine(QObject *parent)
    : QObject(parent)
    , m_hasLocalPort(false)
    , m_hasPeerPort(false)
    , m_hasLocalUnit(false)
    , m_hasPeerUnit(false)
    , m_hasDiaodu(false)
    , m_started(false)
    , m_hasEval(false)
    , m_timeoutMs(3000)
    , m_nowMs(0)
    , m_timerId(0)
    , m_timerClock()
    , m_stickyMaster(false)
    , m_deterministicTieBreak(false)
    , m_confirmMs(0)
    , m_minDwellMs(0)
    , m_peerReportedRole(RoleUnknown)
    , m_peerReportedEpoch(0)
    , m_peerLinkBidirectional(true)
    , m_witnessConfigured(false)
    , m_witnessReachable(true)
    , m_localEpoch(0)
    , m_masterSinceMs(-1)
    , m_promotePendingSinceMs(-1)
    , m_dualMasterConflict(false)
    , m_localTieNonce(0)
    , m_peerTieNonce(0)
{
}

void StandbyMachine::setHeartbeatTimeoutMs(int timeoutMs)
{
    if (timeoutMs <= 0) {
        return;
    }
    m_timeoutMs = timeoutMs;
    if (m_started) {
        evaluate(m_nowMs);
    }
}

qint64 StandbyMachine::heartbeatTimeoutMs() const
{
    return m_timeoutMs;
}

void StandbyMachine::setStickyMaster(bool enabled)
{
    m_stickyMaster = enabled;
}

bool StandbyMachine::stickyMaster() const
{
    return m_stickyMaster;
}

void StandbyMachine::setDeterministicTieBreak(bool enabled)
{
    m_deterministicTieBreak = enabled;
}

bool StandbyMachine::deterministicTieBreak() const
{
    return m_deterministicTieBreak;
}

void StandbyMachine::setRoleChangeConfirmMs(qint64 confirmMs)
{
    m_confirmMs = confirmMs > 0 ? confirmMs : 0;
}

qint64 StandbyMachine::roleChangeConfirmMs() const
{
    return m_confirmMs;
}

void StandbyMachine::setMinDwellMs(qint64 dwellMs)
{
    m_minDwellMs = dwellMs > 0 ? dwellMs : 0;
}

qint64 StandbyMachine::minDwellMs() const
{
    return m_minDwellMs;
}

void StandbyMachine::setPeerReportedRole(Role role, quint32 epoch)
{
    m_peerReportedRole = role;
    m_peerReportedEpoch = epoch;
}

void StandbyMachine::setPeerLinkBidirectional(bool bidirectional)
{
    m_peerLinkBidirectional = bidirectional;
}

void StandbyMachine::setWitnessState(bool configured, bool reachable)
{
    m_witnessConfigured = configured;
    m_witnessReachable = reachable;
}

void StandbyMachine::setTieBreakNonces(quint64 localNonce, quint64 peerNonce)
{
    m_localTieNonce = localNonce;
    m_peerTieNonce = peerNonce;
}

quint32 StandbyMachine::localEpoch() const
{
    return m_localEpoch;
}

bool StandbyMachine::dualMasterConflictDetected() const
{
    return m_dualMasterConflict;
}

void StandbyMachine::setLocalNode(const RtNodeInfo &info)
{
    assignNode(m_local, info);
}

void StandbyMachine::setPeerNode(const RtNodeInfo &info)
{
    assignNode(m_peer, info);
}

void StandbyMachine::setSysInfo(const SysInfoTable &info)
{
    m_sys = info;
    if (m_started) {
        evaluate(m_nowMs);
    }
}

void StandbyMachine::setLocalCommPort(const CfgCommPort &port)
{
    assignPort(m_localPort, m_hasLocalPort, port);
}

void StandbyMachine::setPeerCommPort(const CfgCommPort &port)
{
    assignPort(m_peerPort, m_hasPeerPort, port);
}

void StandbyMachine::setLocalUnit(const RtUnitInfo &unit)
{
    assignUnit(m_localUnit, m_hasLocalUnit, unit);
}

void StandbyMachine::setPeerUnit(const RtUnitInfo &unit)
{
    assignUnit(m_peerUnit, m_hasPeerUnit, unit);
}

void StandbyMachine::setDiaodu(const CfgDiaodu &diaodu)
{
    m_diaodu = diaodu;
    m_hasDiaodu = true;
    if (m_started) {
        evaluate(m_nowMs);
    }
}

void StandbyMachine::markHeartbeat(MachineSide side, qint64 nowMs)
{
    if (nowMs > m_nowMs) {
        m_nowMs = nowMs;
    }
    if (side == MachineSidePeer) {
        m_peer.lastHeartbeatMs = nowMs;
    } else {
        m_local.lastHeartbeatMs = nowMs;
    }
}

void StandbyMachine::start(qint64 nowMs)
{
    m_nowMs = nowMs;
    m_started = true;
    evaluate(nowMs);
}

void StandbyMachine::tick(qint64 nowMs)
{
    m_nowMs = nowMs;
    if (!m_started) {
        return;
    }
    evaluate(nowMs);
}

bool StandbyMachine::startHeartbeatTimer()
{
    // 计时器只证明本进程还在，不发送报文。使用单调时钟，避免系统对时跳变引发误超时。
    if (QCoreApplication::instance() == nullptr) {
        return false;
    }
    m_timerClock.start();
    const qint64 nowMs = m_timerClock.elapsed();
    markHeartbeat(MachineSideLocal, nowMs);
    if (m_timerId != 0) {
        killTimer(m_timerId);
        m_timerId = 0;
    }
    int interval = 1000;
    if (m_timeoutMs <= 1) {
        interval = 1;
    } else if (m_timeoutMs / 3 > 60000) {
        interval = 60000;
    } else {
        interval = static_cast<int>(m_timeoutMs / 3);
    }
    m_timerId = startTimer(interval);
    if (!m_started) {
        start(nowMs);
    } else {
        tick(nowMs);
    }
    return m_timerId != 0;
}

bool StandbyMachine::heartbeatTimerActive() const
{
    return m_timerId != 0;
}

Role StandbyMachine::localRole() const
{
    return m_local.role;
}

Role StandbyMachine::peerRole() const
{
    return m_peer.role;
}

LinkState StandbyMachine::netState(MachineSide side, NetPlane plane) const
{
    const RtNodeInfo &info = runtime(side).info;
    const NumberField &card = (plane == NetPlaneB) ? info.card2Status : info.card1Status;
    if (cardOnline(card)) {
        return LinkOnline;
    }
    return LinkOffline;
}

NetPicture StandbyMachine::netPicture(MachineSide side, NetPlane plane) const
{
    NetPicture picture;
    picture.state = netState(side, plane);
    if (plane == NetPlaneB) {
        picture.yxId = m_sys.bNetYxId;
    } else {
        picture.yxId = m_sys.aNetYxId;
    }
    const RtUnitInfo *unit = unitOf(side);
    if (unit != nullptr) {
        if (plane == NetPlaneB) {
            picture.channelYxId = unit->bChannelUsingYxId;
        } else {
            picture.channelYxId = unit->aChannelUsingYxId;
        }
    }
    return picture;
}

bool StandbyMachine::dualNetEnabled(MachineSide side) const
{
    const NodeRuntime &node = runtime(side);
    const RtUnitInfo *unit = unitOf(side);
    const CfgCommPort *port = portOf(side);

    // 装置通道、节点、系统或 B 网绑定，任一标明双网就按双网裁决。
    if (unit != nullptr && fieldEquals(unit->doubleNet, DoubleNetDual)) {
        return true;
    }
    if (fieldEquals(node.info.bDoubleNet, DoubleNetDual)) {
        return true;
    }
    if (fieldEquals(m_sys.netMode, NetModeDual)) {
        return true;
    }
    if (port != nullptr && fieldEquals(port->boundNet, BoundNetB)) {
        return true;
    }
    // 节点明确写了单网，且上面都没有双网要求，才只看 A。
    if (fieldEquals(node.info.bDoubleNet, DoubleNetSingle)) {
        return false;
    }
    // 两块网卡都有状态时不退回单网。
    if (!node.info.card1Status.isNull && !node.info.card2Status.isNull) {
        return true;
    }
    return false;
}

CarryPlane StandbyMachine::carryingPlane(MachineSide side) const
{
    CarryPlane result;
    const RtNodeInfo &info = runtime(side).info;
    if (cardOnline(info.card1Status)) {
        result.valid = true;
        result.plane = NetPlaneA;
        return result;
    }
    if (dualNetEnabled(side) && cardOnline(info.card2Status)) {
        result.valid = true;
        result.plane = NetPlaneB;
        return result;
    }
    return result;
}

int StandbyMachine::suggestedMainSlaveStatus(MachineSide side) const
{
    const Role role = runtime(side).role;
    if (role == RoleMaster) {
        return static_cast<int>(MainSlaveStatusMaster);
    }
    if (role == RoleStandby) {
        return static_cast<int>(MainSlaveStatusStandby);
    }
    return static_cast<int>(MainSlaveStatusUnknown);
}

NumberField StandbyMachine::activePortInsectId(MachineSide side) const
{
    const Role role = runtime(side).role;
    if (role != RoleMaster && role != RoleStandby) {
        return NumberField();
    }
    const CarryPlane carry = carryingPlane(side);
    if (!carry.valid) {
        return NumberField();
    }
    return insectForPlane(side, carry.plane);
}

NumberField StandbyMachine::activeUnitPort(MachineSide side) const
{
    const Role role = runtime(side).role;
    if (role != RoleMaster && role != RoleStandby) {
        return NumberField();
    }
    const RtUnitInfo *unit = unitOf(side);
    if (unit == nullptr) {
        return NumberField();
    }
    const CarryPlane carry = carryingPlane(side);
    if (!carry.valid) {
        return NumberField();
    }
    if (carry.plane == NetPlaneB) {
        return unit->portB;
    }
    return unit->portA;
}

NumberField StandbyMachine::activeChannelUsingYx(MachineSide side) const
{
    const Role role = runtime(side).role;
    if (role != RoleMaster && role != RoleStandby) {
        return NumberField();
    }
    const RtUnitInfo *unit = unitOf(side);
    if (unit == nullptr) {
        return NumberField();
    }
    const CarryPlane carry = carryingPlane(side);
    if (!carry.valid) {
        return NumberField();
    }
    if (carry.plane == NetPlaneB) {
        return unit->bChannelUsingYxId;
    }
    return unit->aChannelUsingYxId;
}

NumberField StandbyMachine::activeStationId(MachineSide side) const
{
    if (!m_hasDiaodu) {
        return NumberField();
    }
    const Role role = runtime(side).role;
    if (role == RoleMaster) {
        return m_diaodu.masterStationId;
    }
    if (role == RoleStandby) {
        return m_diaodu.slaveStationId;
    }
    return NumberField();
}

QVector<SwitchRecord> StandbyMachine::switchRecords() const
{
    return m_records;
}

RtNodeInfo StandbyMachine::localNode() const
{
    RtNodeInfo copy = m_local.info;
    copy.forgetAddresses();
    return copy;
}

RtNodeInfo StandbyMachine::peerNode() const
{
    RtNodeInfo copy = m_peer.info;
    copy.forgetAddresses();
    return copy;
}

RtUnitInfo StandbyMachine::localUnit() const
{
    RtUnitInfo copy = m_localUnit;
    copy.forgetAddresses();
    return copy;
}

RtUnitInfo StandbyMachine::peerUnit() const
{
    RtUnitInfo copy = m_peerUnit;
    copy.forgetAddresses();
    return copy;
}

CfgCommPort StandbyMachine::localCommPort() const
{
    CfgCommPort copy = m_localPort;
    copy.forgetAddresses();
    return copy;
}

CfgCommPort StandbyMachine::peerCommPort() const
{
    CfgCommPort copy = m_peerPort;
    copy.forgetAddresses();
    return copy;
}

bool StandbyMachine::storesNodeAddress() const
{
    if (textSet(m_local.info.nodeIp1) || textSet(m_local.info.nodeIp2) || textSet(m_local.info.nodeIp3)) {
        return true;
    }
    if (textSet(m_peer.info.nodeIp1) || textSet(m_peer.info.nodeIp2) || textSet(m_peer.info.nodeIp3)) {
        return true;
    }
    if (textSet(m_localUnit.ipA) || textSet(m_localUnit.ipB) || textSet(m_peerUnit.ipA) || textSet(m_peerUnit.ipB)) {
        return true;
    }
    if (textSet(m_localPort.paraNetAddr) || textSet(m_localPort.paraNetAddrB)) {
        return true;
    }
    if (textSet(m_peerPort.paraNetAddr) || textSet(m_peerPort.paraNetAddrB)) {
        return true;
    }
    return false;
}

bool StandbyMachine::redundancyEnabled() const
{
    if (m_sys.serverMode == static_cast<int>(ServerModeDual)) {
        return true;
    }
    if (m_sys.serverMode != static_cast<int>(ServerModeSingle)) {
        return true;
    }
    if (!m_sys.fronterMode.isNull && m_sys.fronterMode.value != static_cast<int>(FronterModeSingle)) {
        return true;
    }
    const PairStyle style = pairStyle();
    if (style == PairStyleDualMain || style == PairStyleInvalid) {
        return true;
    }
    return false;
}

PairStyle StandbyMachine::pairStyle() const
{
    bool anyDual = false;
    bool anyBad = false;
    noteStyle(m_local.info.doubleMainOrMainSlave, &anyDual, &anyBad);
    noteStyle(m_peer.info.doubleMainOrMainSlave, &anyDual, &anyBad);
    if (anyBad) {
        return PairStyleInvalid;
    }
    if (anyDual) {
        return PairStyleDualMain;
    }
    return PairStyleMainSlave;
}

void StandbyMachine::timerEvent(QTimerEvent *event)
{
    if (event != nullptr && m_timerId != 0 && event->timerId() == m_timerId) {
        const qint64 nowMs = m_timerClock.elapsed();
        markHeartbeat(MachineSideLocal, nowMs);
        tick(nowMs);
        return;
    }
    QObject::timerEvent(event);
}

void StandbyMachine::assignNode(NodeRuntime &slot, const RtNodeInfo &info)
{
    RtNodeInfo cleaned = info;
    cleaned.forgetAddresses();
    slot.info = cleaned;
    if (!m_started || !slot.seeded) {
        slot.role = roleFromMainSlave(cleaned.mainSlaveStatus);
        slot.seeded = true;
    }
    if (m_started) {
        evaluate(m_nowMs);
    }
}

void StandbyMachine::assignPort(CfgCommPort &slot, bool &present, const CfgCommPort &port)
{
    CfgCommPort cleaned = port;
    cleaned.forgetAddresses();
    slot = cleaned;
    present = true;
    if (m_started) {
        evaluate(m_nowMs);
    }
}

void StandbyMachine::assignUnit(RtUnitInfo &slot, bool &present, const RtUnitInfo &unit)
{
    RtUnitInfo cleaned = unit;
    cleaned.forgetAddresses();
    slot = cleaned;
    present = true;
    if (m_started) {
        evaluate(m_nowMs);
    }
}

void StandbyMachine::evaluate(qint64 nowMs)
{
    // 只改角色和双网承载。不组报文，不收发；收发仍归 TCP/UDP 总线。
    m_nowMs = nowMs;
    m_local.info.forgetAddresses();
    m_peer.info.forgetAddresses();
    m_localUnit.forgetAddresses();
    m_peerUnit.forgetAddresses();
    m_localPort.forgetAddresses();
    m_peerPort.forgetAddresses();

    const bool localUp = sideUp(MachineSideLocal, nowMs);
    const bool peerUp = sideUp(MachineSidePeer, nowMs);
    const Role healthyLoser = redundancyEnabled() ? RoleStandby : RoleUnknown;
    m_dualMasterConflict = false;

    Role newLocal = RoleUnknown;
    Role newPeer = RoleUnknown;
    SwitchReason localReason = SwitchReasonConfig;
    SwitchReason peerReason = SwitchReasonConfig;

    if (!localUp && !peerUp) {
        m_promotePendingSinceMs = -1;
        localReason = downReason(MachineSideLocal, nowMs);
        peerReason = downReason(MachineSidePeer, nowMs);
    } else if (localUp && !peerUp) {
        const SwitchReason cause = downReason(MachineSidePeer, nowMs);
        localReason = cause;
        peerReason = cause;
        if (m_witnessConfigured && !m_witnessReachable) {
            // 对端失联且外部见证点亦不可达：判定本机处于孤岛，禁止升主；若曾为主则主动降备避让。
            m_promotePendingSinceMs = -1;
            newLocal = healthyLoser;
            newPeer = RoleUnknown;
            localReason = SwitchReasonNic;
        } else if (m_local.role == RoleMaster) {
            m_promotePendingSinceMs = -1;
            newLocal = RoleMaster;
        } else if (m_confirmMs > 0 && m_hasEval && (m_peer.wasUp || m_promotePendingSinceMs >= 0)) {
            // 备机升主防抖：持续观测到对端失联满 m_confirmMs 后才升主，避免瞬时心跳抖动导致切换。
            if (m_promotePendingSinceMs < 0) {
                m_promotePendingSinceMs = nowMs;
            }
            if (nowMs >= m_promotePendingSinceMs && (nowMs - m_promotePendingSinceMs) >= m_confirmMs) {
                m_promotePendingSinceMs = -1;
                newLocal = RoleMaster;
            } else {
                newLocal = healthyLoser;
                newPeer = m_peer.role;
            }
        } else {
            m_promotePendingSinceMs = -1;
            newLocal = RoleMaster;
        }
    } else if (!localUp && peerUp) {
        m_promotePendingSinceMs = -1;
        newPeer = RoleMaster;
        const SwitchReason cause = downReason(MachineSideLocal, nowMs);
        localReason = cause;
        peerReason = cause;
    } else {
        m_promotePendingSinceMs = -1;
        int preferred = preferredSide();
        if (preferred == 0 && m_deterministicTieBreak) {
            preferred = tieBreakSide();
        }
        const bool peerClaimsMaster = (m_peerReportedRole == RoleMaster);
        const bool localIsMaster = (m_local.role == RoleMaster);
        const SwitchReason reason = recoveryOrConfig(localUp, peerUp);
        localReason = reason;
        peerReason = reason;

        if (!m_peerLinkBidirectional) {
            // 单向链路（本机收得到对端，但对端回执显示收不到本机）：对端收不到本机心跳即将或已经升主，
            // 本机无法与对端维持双向心跳确认，必须主动退让为备机，彻底杜绝无察觉双主。
            newLocal = healthyLoser;
            newPeer = RoleMaster;
            localReason = SwitchReasonNic;
            peerReason = SwitchReasonNic;
        } else if (localIsMaster && peerClaimsMaster) {
            // 双主冲突检测：按（任期号优先，其次偏好与确定性兜底）立刻让败方降备。
            m_dualMasterConflict = true;
            bool localWins = false;
            if (m_localEpoch != m_peerReportedEpoch) {
                localWins = m_localEpoch > m_peerReportedEpoch;
            } else if (preferred != 0) {
                localWins = (preferred == 1);
            } else {
                localWins = (tieBreakSide() == 1);
            }
            if (localWins) {
                newLocal = RoleMaster;
                newPeer = healthyLoser;
                if (m_localEpoch <= m_peerReportedEpoch) {
                    m_localEpoch = m_peerReportedEpoch + 1u;
                }
            } else {
                newLocal = healthyLoser;
                newPeer = RoleMaster;
            }
            localReason = SwitchReasonConfig;
            peerReason = SwitchReasonConfig;
        } else if (m_stickyMaster) {
            // 非抢占粘滞主备：现任主机保持主权，刚恢复的优先主机先以备机身份追平断面与日志。
            if (localIsMaster) {
                newLocal = RoleMaster;
                newPeer = healthyLoser;
            } else if (peerClaimsMaster) {
                newLocal = healthyLoser;
                newPeer = RoleMaster;
            } else if (preferred == 0) {
                newLocal = RoleDualMaster;
                newPeer = RoleDualMaster;
                localReason = SwitchReasonConfig;
                peerReason = SwitchReasonConfig;
            } else if (preferred == 1) {
                newLocal = RoleMaster;
                newPeer = healthyLoser;
            } else {
                newPeer = RoleMaster;
                newLocal = healthyLoser;
            }
        } else {
            if (preferred == 0) {
                // DEFAULTMAINSERVER 和 HOSTSLAVEPROP 都分不出唯一主机。
                newLocal = RoleDualMaster;
                newPeer = RoleDualMaster;
                localReason = SwitchReasonConfig;
                peerReason = SwitchReasonConfig;
            } else if (localIsMaster && preferred == 2 && m_minDwellMs > 0 && m_masterSinceMs >= 0
                       && nowMs >= m_masterSinceMs && (nowMs - m_masterSinceMs) < m_minDwellMs) {
                newLocal = RoleMaster;
                newPeer = healthyLoser;
            } else if (preferred == 1) {
                newLocal = RoleMaster;
                newPeer = healthyLoser;
            } else {
                newPeer = RoleMaster;
                newLocal = healthyLoser;
            }
        }
    }

    if (newLocal == RoleMaster && newPeer == RoleMaster) {
        newLocal = RoleDualMaster;
        newPeer = RoleDualMaster;
        localReason = SwitchReasonConfig;
        peerReason = SwitchReasonConfig;
    }

    const Role prevLocalRole = m_local.role;
    assignRole(m_local, MachineSideLocal, newLocal, localReason, nowMs);
    assignRole(m_peer, MachineSidePeer, newPeer, peerReason, nowMs);

    if (m_local.role == RoleMaster && prevLocalRole != RoleMaster) {
        m_localEpoch = (m_localEpoch >= m_peerReportedEpoch ? m_localEpoch : m_peerReportedEpoch) + 1u;
        m_masterSinceMs = nowMs;
    } else if (m_local.role != RoleMaster) {
        m_masterSinceMs = -1;
    }

    if (!localUp) {
        m_local.hasFall = true;
        m_local.fallReason = downReason(MachineSideLocal, nowMs);
    }
    m_local.wasUp = localUp;
    if (!peerUp) {
        m_peer.hasFall = true;
        m_peer.fallReason = downReason(MachineSidePeer, nowMs);
    }
    m_peer.wasUp = peerUp;
    m_hasEval = true;
}

void StandbyMachine::assignRole(NodeRuntime &slot, MachineSide side, Role role, SwitchReason reason, qint64 nowMs)
{
    if (slot.role == role) {
        return;
    }
    SwitchRecord record;
    record.timeMs = nowMs;
    record.side = side;
    record.oldRole = slot.role;
    record.newRole = role;
    record.reason = reason;
    m_records.append(record);
    if (m_records.size() > kMaxSwitchRecords) {
        m_records.remove(0);
    }
    slot.role = role;
}

bool StandbyMachine::nicUsable(MachineSide side) const
{
    const RtNodeInfo &info = runtime(side).info;
    const bool cardA = cardOnline(info.card1Status);
    const bool cardB = cardOnline(info.card2Status);
    if (dualNetEnabled(side)) {
        return cardA || cardB;
    }
    return cardA;
}

bool StandbyMachine::heartbeatFresh(const NodeRuntime &node, qint64 nowMs) const
{
    if (node.lastHeartbeatMs < 0) {
        return false;
    }
    if (nowMs < node.lastHeartbeatMs) {
        return false;
    }
    return (nowMs - node.lastHeartbeatMs) <= m_timeoutMs;
}

bool StandbyMachine::sideUp(MachineSide side, qint64 nowMs) const
{
    const NodeRuntime &node = runtime(side);
    if (!listedOnline(node.info)) {
        return false;
    }
    if (!heartbeatFresh(node, nowMs)) {
        return false;
    }
    if (!nicUsable(side)) {
        return false;
    }
    return true;
}

SwitchReason StandbyMachine::downReason(MachineSide side, qint64 nowMs) const
{
    const NodeRuntime &node = runtime(side);
    // 节点不在线或心跳超时记为节点。节点仍在而所需网卡都不可用，记为网卡。
    if (!listedOnline(node.info) || !heartbeatFresh(node, nowMs)) {
        return SwitchReasonNode;
    }
    return SwitchReasonNic;
}

int StandbyMachine::preferredSide() const
{
    const QString key = m_sys.defaultMainServer.trimmed();
    if (!key.isEmpty()) {
        const bool localHit = (m_local.info.nodeName.trimmed() == key);
        const bool peerHit = (m_peer.info.nodeName.trimmed() == key);
        if (localHit && !peerHit) {
            return 1;
        }
        if (peerHit && !localHit) {
            return 2;
        }
    }
    const bool localMasterProp = (m_local.info.hostSlaveProp == static_cast<int>(HostPropMaster));
    const bool peerMasterProp = (m_peer.info.hostSlaveProp == static_cast<int>(HostPropMaster));
    if (localMasterProp && !peerMasterProp) {
        return 1;
    }
    if (peerMasterProp && !localMasterProp) {
        return 2;
    }
    return 0;
}

int StandbyMachine::tieBreakSide() const
{
    const QString localName = m_local.info.nodeName.trimmed();
    const QString peerName = m_peer.info.nodeName.trimmed();
    if (localName != peerName) {
        return localName < peerName ? 1 : 2;
    }
    if (!m_local.info.abFlag.isNull && !m_peer.info.abFlag.isNull
        && m_local.info.abFlag.value != m_peer.info.abFlag.value) {
        return m_local.info.abFlag.value < m_peer.info.abFlag.value ? 1 : 2;
    }
    if (m_localTieNonce != 0 && m_peerTieNonce != 0 && m_localTieNonce != m_peerTieNonce) {
        return m_localTieNonce < m_peerTieNonce ? 1 : 2;
    }
    // 两端节点名、abFlag 与进程令牌完全无法区分时返回 0（不定/冲突退让），严禁两端同判自己胜出导致永久双主。
    return 0;
}

SwitchReason StandbyMachine::recoveryOrConfig(bool localUp, bool peerUp) const
{
    if (!m_hasEval) {
        return SwitchReasonConfig;
    }
    const bool localBack = localUp && !m_local.wasUp && m_local.hasFall;
    const bool peerBack = peerUp && !m_peer.wasUp && m_peer.hasFall;
    if (!localBack && !peerBack) {
        return SwitchReasonConfig;
    }
    if (localBack && peerBack) {
        if (m_local.fallReason == SwitchReasonNode || m_peer.fallReason == SwitchReasonNode) {
            return SwitchReasonNode;
        }
        return SwitchReasonNic;
    }
    if (localBack) {
        return m_local.fallReason;
    }
    return m_peer.fallReason;
}

NumberField StandbyMachine::insectForPlane(MachineSide side, NetPlane plane) const
{
    const NodeRuntime &node = runtime(side);
    const RtUnitInfo *unit = unitOf(side);
    const CfgCommPort *port = portOf(side);
    const Role role = node.role;

    if (plane == NetPlaneA) {
        if (unit != nullptr && !unit->mainPortInsectId.isNull) {
            return unit->mainPortInsectId;
        }
        if (port != nullptr && portAllows(*port, NetPlaneA) && portIsMainDuty(*port)) {
            return NumberField::of(port->portInsectId);
        }
        if (!node.info.mainPortSeqInsect.isNull) {
            return node.info.mainPortSeqInsect;
        }
        if (m_hasDiaodu && role == RoleMaster && !m_diaodu.masterPortInsectId.isNull) {
            return m_diaodu.masterPortInsectId;
        }
        if (m_hasDiaodu && role == RoleStandby && !m_diaodu.slavePortInsectId.isNull) {
            return m_diaodu.slavePortInsectId;
        }
        return NumberField();
    }

    if (unit != nullptr && !unit->slavePortInsectId.isNull) {
        return unit->slavePortInsectId;
    }
    if (port != nullptr && portAllows(*port, NetPlaneB)) {
        if (!port->slavePortInsectId.isNull) {
            return port->slavePortInsectId;
        }
        if (fieldEquals(port->boundNet, BoundNetB)) {
            return NumberField::of(port->portInsectId);
        }
    }
    if (!node.info.slavePortSeqInsect.isNull) {
        return node.info.slavePortSeqInsect;
    }
    return NumberField();
}

StandbyMachine::NodeRuntime &StandbyMachine::runtime(MachineSide side)
{
    if (side == MachineSidePeer) {
        return m_peer;
    }
    return m_local;
}

const StandbyMachine::NodeRuntime &StandbyMachine::runtime(MachineSide side) const
{
    if (side == MachineSidePeer) {
        return m_peer;
    }
    return m_local;
}

const CfgCommPort *StandbyMachine::portOf(MachineSide side) const
{
    if (side == MachineSidePeer) {
        if (!m_hasPeerPort) {
            return nullptr;
        }
        return &m_peerPort;
    }
    if (!m_hasLocalPort) {
        return nullptr;
    }
    return &m_localPort;
}

const RtUnitInfo *StandbyMachine::unitOf(MachineSide side) const
{
    if (side == MachineSidePeer) {
        if (!m_hasPeerUnit) {
            return nullptr;
        }
        return &m_peerUnit;
    }
    if (!m_hasLocalUnit) {
        return nullptr;
    }
    return &m_localUnit;
}

} // namespace standby
} // namespace arp
