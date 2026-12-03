#include "arp/standby/standby_machine.h"
#include "arp/core/cli.h"

#include <QCoreApplication>
#include <QString>

#include <cstdio>

using namespace arp::standby;

namespace {

const char *g_case = "";

#define CHECK(cond) \
    do { \
        if (!(cond)) { \
            fprintf(stderr, "FAIL %s %s:%d %s\n", g_case, __FILE__, __LINE__, #cond); \
            return false; \
        } \
    } while (0)

QString u8(const char *text)
{
    return QString::fromUtf8(text);
}

RtNodeInfo makeNode(int prop, int mainStatus, const char *name)
{
    RtNodeInfo node;
    node.hostSlaveProp = prop;
    node.mainSlaveStatus = NumberField::of(mainStatus);
    node.nodeStatus = NumberField::of(NodeStatusOnline);
    node.card1Status = NumberField::of(CardStatusOnline);
    node.card2Status = NumberField::of(CardStatusOnline);
    node.bDoubleNet = NumberField::of(DoubleNetDual);
    node.doubleMainOrMainSlave = NumberField::of(RedundancyMainSlave);
    node.nodeName = u8(name);
    node.nodeIp1 = u8("token-1");
    node.nodeIp2 = u8("token-2");
    node.nodeIp3 = u8("token-3");
    return node;
}

RtUnitInfo makeUnit(int mainInsect, int slaveInsect)
{
    RtUnitInfo unit;
    unit.doubleNet = NumberField::of(DoubleNetDual);
    unit.ipA = u8("token-ipa");
    unit.ipB = u8("token-ipb");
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
    port.paraNetAddr = u8("token-pa");
    port.paraNetAddrB = u8("token-pb");
    return port;
}

SysInfoTable dualSys(const char *name)
{
    SysInfoTable sys;
    sys.serverMode = ServerModeDual;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    sys.netMode = NumberField::of(NetModeDual);
    sys.defaultMainServer = u8(name);
    sys.aNetYxId = NumberField::of(8101);
    sys.bNetYxId = NumberField::of(8102);
    return sys;
}

void arm(StandbyMachine &machine, qint64 nowMs)
{
    machine.markHeartbeat(MachineSideLocal, nowMs);
    machine.markHeartbeat(MachineSidePeer, nowMs);
    machine.start(nowMs);
}

int countSwitch(const StandbyMachine &machine, MachineSide side, Role oldRole, Role newRole, SwitchReason reason, qint64 timeMs)
{
    const QVector<SwitchRecord> records = machine.switchRecords();
    int found = 0;
    for (int i = 0; i < records.size(); ++i) {
        const SwitchRecord &record = records.at(i);
        if (record.side != side || record.oldRole != oldRole || record.newRole != newRole || record.reason != reason) {
            continue;
        }
        if (timeMs >= 0 && record.timeMs != timeMs) {
            continue;
        }
        found += 1;
    }
    return found;
}

bool reasonsOk(const StandbyMachine &machine)
{
    const QVector<SwitchRecord> records = machine.switchRecords();
    for (int i = 0; i < records.size(); ++i) {
        const SwitchReason reason = records.at(i).reason;
        if (reason != SwitchReasonNic && reason != SwitchReasonNode && reason != SwitchReasonConfig) {
            return false;
        }
    }
    return true;
}

bool bookOk(const StandbyMachine &machine)
{
    if (machine.localRole() == RoleMaster && machine.peerRole() == RoleMaster) {
        return false;
    }
    const int localStatus = machine.suggestedMainSlaveStatus(MachineSideLocal);
    const int peerStatus = machine.suggestedMainSlaveStatus(MachineSidePeer);
    if (localStatus == static_cast<int>(MainSlaveStatusMaster)
        && peerStatus == static_cast<int>(MainSlaveStatusMaster)) {
        return false;
    }
    if (machine.storesNodeAddress()) {
        return false;
    }
    if (!machine.localNode().nodeIp1.isEmpty() || !machine.localNode().nodeIp2.isEmpty()) {
        return false;
    }
    if (!machine.localUnit().ipA.isEmpty() || !machine.localUnit().ipB.isEmpty()) {
        return false;
    }
    if (!machine.localCommPort().paraNetAddr.isEmpty() || !machine.localCommPort().paraNetAddrB.isEmpty()) {
        return false;
    }
    if (!machine.peerCommPort().paraNetAddr.isEmpty() || !machine.peerCommPort().paraNetAddrB.isEmpty()) {
        return false;
    }
    return reasonsOk(machine);
}

bool testDualPath()
{
    StandbyMachine machine;
    machine.setHeartbeatTimeoutMs(3000);
    machine.setSysInfo(dualSys("n-main"));

    RtNodeInfo local = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    local.abFlag = NumberField::of(1);
    RtNodeInfo peer = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    peer.abFlag = NumberField::of(0);
    machine.setLocalNode(local);
    machine.setPeerNode(peer);
    machine.setLocalUnit(makeUnit(61, 62));
    machine.setPeerUnit(makeUnit(71, 72));
    machine.setLocalCommPort(makePort(11, 22));

    CfgDiaodu diaodu;
    diaodu.masterStationId = NumberField::of(7);
    diaodu.slaveStationId = NumberField::of(8);
    machine.setDiaodu(diaodu);
    arm(machine, 1000);

    CHECK(machine.localRole() == RoleMaster);
    CHECK(machine.peerRole() == RoleStandby);
    CHECK(machine.switchRecords().isEmpty());
    CHECK(machine.dualNetEnabled(MachineSideLocal));
    CHECK(machine.carryingPlane(MachineSideLocal).valid);
    CHECK(machine.carryingPlane(MachineSideLocal).plane == NetPlaneA);
    CHECK(machine.activePortInsectId(MachineSideLocal).value == 61);
    CHECK(machine.activeUnitPort(MachineSideLocal).value == 4001);
    CHECK(machine.activeChannelUsingYx(MachineSideLocal).value == 9101);
    CHECK(machine.activePortInsectId(MachineSidePeer).value == 71);
    CHECK(machine.activeStationId(MachineSideLocal).value == 7);
    CHECK(machine.activeStationId(MachineSidePeer).value == 8);
    CHECK(machine.netState(MachineSideLocal, NetPlaneA) == LinkOnline);
    CHECK(machine.netState(MachineSideLocal, NetPlaneB) == LinkOnline);
    CHECK(machine.netPicture(MachineSideLocal, NetPlaneA).yxId.value == 8101);
    CHECK(machine.netPicture(MachineSideLocal, NetPlaneA).channelYxId.value == 9101);
    CHECK(machine.netPicture(MachineSideLocal, NetPlaneB).yxId.value == 8102);

    local.card1Status = NumberField::of(CardStatusOffline);
    machine.setLocalNode(local);
    CHECK(machine.localRole() == RoleMaster);
    CHECK(machine.peerRole() == RoleStandby);
    CHECK(machine.switchRecords().isEmpty());
    CHECK(machine.carryingPlane(MachineSideLocal).plane == NetPlaneB);
    CHECK(machine.activePortInsectId(MachineSideLocal).value == 62);
    CHECK(machine.activeUnitPort(MachineSideLocal).value == 4002);
    CHECK(machine.activeChannelUsingYx(MachineSideLocal).value == 9102);
    CHECK(machine.netState(MachineSideLocal, NetPlaneA) == LinkOffline);
    CHECK(machine.netState(MachineSideLocal, NetPlaneB) == LinkOnline);

    local.card2Status = NumberField::of(CardStatusOffline);
    machine.setLocalNode(local);
    CHECK(machine.localRole() == RoleUnknown);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(countSwitch(machine, MachineSideLocal, RoleMaster, RoleUnknown, SwitchReasonNic, 1000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleStandby, RoleMaster, SwitchReasonNic, 1000) == 1);

    local.card1Status = NumberField::of(CardStatusOnline);
    local.card2Status = NumberField::of(CardStatusOnline);
    machine.setLocalNode(local);
    CHECK(machine.localRole() == RoleMaster);
    CHECK(machine.peerRole() == RoleStandby);
    CHECK(countSwitch(machine, MachineSideLocal, RoleUnknown, RoleMaster, SwitchReasonNic, 1000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleMaster, RoleStandby, SwitchReasonNic, 1000) == 1);
    CHECK(bookOk(machine));
    return true;
}

bool testNodeFailover()
{
    StandbyMachine machine;
    machine.setSysInfo(dualSys("n-main"));
    RtNodeInfo local = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    RtNodeInfo peer = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    machine.setLocalNode(local);
    machine.setPeerNode(peer);
    machine.setLocalUnit(makeUnit(61, 62));
    arm(machine, 2000);
    CHECK(machine.localRole() == RoleStandby);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(machine.switchRecords().isEmpty());

    peer.nodeStatus = NumberField::of(NodeStatusOffline);
    machine.setPeerNode(peer);
    CHECK(machine.localRole() == RoleMaster);
    CHECK(machine.peerRole() == RoleUnknown);
    CHECK(countSwitch(machine, MachineSideLocal, RoleStandby, RoleMaster, SwitchReasonNode, 2000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleMaster, RoleUnknown, SwitchReasonNode, 2000) == 1);

    peer.nodeStatus = NumberField::of(NodeStatusOnline);
    machine.setPeerNode(peer);
    CHECK(machine.localRole() == RoleStandby);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(countSwitch(machine, MachineSideLocal, RoleMaster, RoleStandby, SwitchReasonNode, 2000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleUnknown, RoleMaster, SwitchReasonNode, 2000) == 1);
    CHECK(bookOk(machine));
    return true;
}

bool testFieldDrivenDual()
{
    StandbyMachine nodeOnly;
    nodeOnly.setSysInfo(dualSys("n-main"));
    RtNodeInfo local = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    local.mainPortSeqInsect = NumberField::of(41);
    local.slavePortSeqInsect = NumberField::of(42);
    RtNodeInfo peer = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    nodeOnly.setLocalNode(local);
    nodeOnly.setPeerNode(peer);
    arm(nodeOnly, 3000);
    CHECK(nodeOnly.activePortInsectId(MachineSideLocal).value == 41);
    local.card1Status = NumberField::of(CardStatusOffline);
    nodeOnly.setLocalNode(local);
    CHECK(nodeOnly.localRole() == RoleMaster);
    CHECK(nodeOnly.dualNetEnabled(MachineSideLocal));
    CHECK(nodeOnly.activePortInsectId(MachineSideLocal).value == 42);
    CHECK(nodeOnly.switchRecords().isEmpty());

    StandbyMachine comm;
    comm.setSysInfo(dualSys("n-main"));
    RtNodeInfo commLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    RtNodeInfo commPeer = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    comm.setLocalNode(commLocal);
    comm.setPeerNode(commPeer);
    comm.setLocalCommPort(makePort(11, 22));
    arm(comm, 3000);
    CHECK(comm.activePortInsectId(MachineSideLocal).value == 11);
    commLocal.card1Status = NumberField::of(CardStatusOffline);
    comm.setLocalNode(commLocal);
    CHECK(comm.localRole() == RoleMaster);
    CHECK(comm.activePortInsectId(MachineSideLocal).value == 22);

    CfgCommPort boundA = makePort(11, 22);
    boundA.boundNet = NumberField::of(BoundNetA);
    comm.setLocalCommPort(boundA);
    CHECK(comm.localRole() == RoleMaster);
    CHECK(comm.activePortInsectId(MachineSideLocal).isNull);

    CfgCommPort boundB = makePort(11, 22);
    boundB.boundNet = NumberField::of(BoundNetB);
    comm.setLocalCommPort(boundB);
    CHECK(comm.activePortInsectId(MachineSideLocal).value == 22);

    StandbyMachine unitDual;
    SysInfoTable singleNet = dualSys("n-main");
    singleNet.netMode = NumberField::of(NetModeSingle);
    unitDual.setSysInfo(singleNet);
    RtNodeInfo unitLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    unitLocal.bDoubleNet = NumberField::of(DoubleNetSingle);
    unitLocal.card1Status = NumberField::of(CardStatusOffline);
    RtNodeInfo unitPeer = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    unitPeer.bDoubleNet = NumberField::of(DoubleNetSingle);
    unitDual.setLocalNode(unitLocal);
    unitDual.setPeerNode(unitPeer);
    unitDual.setLocalUnit(makeUnit(61, 62));
    arm(unitDual, 3000);
    CHECK(unitDual.dualNetEnabled(MachineSideLocal));
    CHECK(unitDual.localRole() == RoleMaster);
    CHECK(unitDual.activePortInsectId(MachineSideLocal).value == 62);
    CHECK(unitDual.activeUnitPort(MachineSideLocal).value == 4002);
    CHECK(unitDual.switchRecords().isEmpty());

    StandbyMachine explicitSingle;
    explicitSingle.setSysInfo(singleNet);
    RtNodeInfo singleLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    singleLocal.bDoubleNet = NumberField::of(DoubleNetSingle);
    singleLocal.card1Status = NumberField::of(CardStatusOffline);
    RtNodeInfo singlePeer = makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back");
    singlePeer.bDoubleNet = NumberField::of(DoubleNetSingle);
    RtUnitInfo singleUnit = makeUnit(61, 62);
    singleUnit.doubleNet = NumberField::of(DoubleNetSingle);
    explicitSingle.setLocalNode(singleLocal);
    explicitSingle.setPeerNode(singlePeer);
    explicitSingle.setLocalUnit(singleUnit);
    arm(explicitSingle, 3000);
    CHECK(!explicitSingle.dualNetEnabled(MachineSideLocal));
    CHECK(explicitSingle.localRole() == RoleUnknown);
    CHECK(explicitSingle.peerRole() == RoleMaster);
    CHECK(explicitSingle.netState(MachineSideLocal, NetPlaneB) == LinkOnline);
    CHECK(countSwitch(explicitSingle, MachineSideLocal, RoleMaster, RoleUnknown, SwitchReasonNic, 3000) == 1);

    CHECK(bookOk(nodeOnly));
    CHECK(bookOk(comm));
    CHECK(bookOk(unitDual));
    CHECK(bookOk(explicitSingle));
    return true;
}

bool testConvergence()
{
    StandbyMachine byName;
    SysInfoTable spaced = dualSys("n-main");
    spaced.defaultMainServer = u8("  n-main  ");
    byName.setSysInfo(spaced);
    RtNodeInfo local = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-back");
    local.abFlag = NumberField::of(0);
    RtNodeInfo peer = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    peer.abFlag = NumberField::of(1);
    byName.setLocalNode(local);
    byName.setPeerNode(peer);
    arm(byName, 4000);
    CHECK(byName.localRole() == RoleStandby);
    CHECK(byName.peerRole() == RoleMaster);
    CHECK(countSwitch(byName, MachineSideLocal, RoleMaster, RoleStandby, SwitchReasonConfig, 4000) == 1);

    StandbyMachine byProp;
    SysInfoTable noDefault = dualSys("n-main");
    noDefault.defaultMainServer.clear();
    byProp.setSysInfo(noDefault);
    RtNodeInfo propLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-back");
    RtNodeInfo propPeer = makeNode(HostPropStandby, MainSlaveStatusMaster, "n-main");
    byProp.setLocalNode(propLocal);
    byProp.setPeerNode(propPeer);
    arm(byProp, 4000);
    CHECK(byProp.localRole() == RoleMaster);
    CHECK(byProp.peerRole() == RoleStandby);
    CHECK(countSwitch(byProp, MachineSidePeer, RoleMaster, RoleStandby, SwitchReasonConfig, 4000) == 1);

    StandbyMachine defaultWins;
    defaultWins.setSysInfo(dualSys("n-back"));
    RtNodeInfo back = makeNode(HostPropStandby, MainSlaveStatusMaster, "n-back");
    back.abFlag = NumberField::of(1);
    RtNodeInfo front = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    front.abFlag = NumberField::of(0);
    defaultWins.setLocalNode(back);
    defaultWins.setPeerNode(front);
    arm(defaultWins, 4000);
    CHECK(defaultWins.localRole() == RoleMaster);
    CHECK(defaultWins.peerRole() == RoleStandby);

    StandbyMachine sameName;
    sameName.setSysInfo(dualSys("n-main"));
    RtNodeInfo sameLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    RtNodeInfo samePeer = makeNode(HostPropStandby, MainSlaveStatusMaster, "n-main");
    sameName.setLocalNode(sameLocal);
    sameName.setPeerNode(samePeer);
    arm(sameName, 4000);
    CHECK(sameName.localRole() == RoleMaster);
    CHECK(sameName.peerRole() == RoleStandby);

    StandbyMachine conflict;
    SysInfoTable emptyDefault = dualSys("n-main");
    emptyDefault.defaultMainServer.clear();
    conflict.setSysInfo(emptyDefault);
    RtNodeInfo conflictLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-back");
    conflictLocal.abFlag = NumberField::of(0);
    RtNodeInfo conflictPeer = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    conflictPeer.abFlag = NumberField::of(1);
    conflict.setLocalNode(conflictLocal);
    conflict.setPeerNode(conflictPeer);
    conflict.setLocalUnit(makeUnit(61, 62));
    arm(conflict, 4000);
    CHECK(conflict.localRole() == RoleDualMaster);
    CHECK(conflict.peerRole() == RoleDualMaster);
    CHECK(conflict.suggestedMainSlaveStatus(MachineSideLocal) == static_cast<int>(MainSlaveStatusUnknown));
    CHECK(conflict.suggestedMainSlaveStatus(MachineSidePeer) == static_cast<int>(MainSlaveStatusUnknown));
    CHECK(conflict.activePortInsectId(MachineSideLocal).isNull);
    CHECK(conflict.activeStationId(MachineSideLocal).isNull);
    CHECK(countSwitch(conflict, MachineSideLocal, RoleMaster, RoleDualMaster, SwitchReasonConfig, 4000) == 1);
    CHECK(countSwitch(conflict, MachineSidePeer, RoleMaster, RoleDualMaster, SwitchReasonConfig, 4000) == 1);

    CHECK(bookOk(byName));
    CHECK(bookOk(byProp));
    CHECK(bookOk(defaultWins));
    CHECK(bookOk(sameName));
    CHECK(bookOk(conflict));
    return true;
}

bool testHeartbeat()
{
    StandbyMachine machine;
    machine.setHeartbeatTimeoutMs(3000);
    machine.setSysInfo(dualSys("n-main"));
    machine.setLocalNode(makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back"));
    machine.setPeerNode(makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main"));
    machine.start(10000);
    CHECK(machine.localRole() == RoleUnknown);
    CHECK(machine.peerRole() == RoleUnknown);
    CHECK(countSwitch(machine, MachineSideLocal, RoleStandby, RoleUnknown, SwitchReasonNode, 10000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleMaster, RoleUnknown, SwitchReasonNode, 10000) == 1);

    machine.markHeartbeat(MachineSideLocal, 10000);
    machine.markHeartbeat(MachineSidePeer, 10000);
    machine.tick(10000);
    CHECK(machine.localRole() == RoleStandby);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(countSwitch(machine, MachineSideLocal, RoleUnknown, RoleStandby, SwitchReasonNode, 10000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleUnknown, RoleMaster, SwitchReasonNode, 10000) == 1);

    const int before = machine.switchRecords().size();
    machine.markHeartbeat(MachineSideLocal, 13000);
    machine.tick(13000);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(machine.switchRecords().size() == before);

    machine.markHeartbeat(MachineSideLocal, 13001);
    machine.tick(13001);
    CHECK(machine.localRole() == RoleMaster);
    CHECK(machine.peerRole() == RoleUnknown);
    CHECK(countSwitch(machine, MachineSideLocal, RoleStandby, RoleMaster, SwitchReasonNode, 13001) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleMaster, RoleUnknown, SwitchReasonNode, 13001) == 1);

    StandbyMachine backward;
    backward.setSysInfo(dualSys("n-main"));
    backward.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main"));
    backward.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back"));
    arm(backward, 5000);
    backward.tick(1000);
    CHECK(backward.localRole() == RoleUnknown);
    CHECK(backward.peerRole() == RoleUnknown);
    CHECK(countSwitch(backward, MachineSideLocal, RoleMaster, RoleUnknown, SwitchReasonNode, 1000) == 1);
    CHECK(countSwitch(backward, MachineSidePeer, RoleStandby, RoleUnknown, SwitchReasonNode, 1000) == 1);
    CHECK(bookOk(machine));
    CHECK(bookOk(backward));
    return true;
}

bool testConfigAndMode()
{
    StandbyMachine machine;
    machine.setSysInfo(dualSys("n-main"));
    machine.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main"));
    machine.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back"));
    arm(machine, 6000);
    CHECK(machine.switchRecords().isEmpty());
    machine.setSysInfo(dualSys("n-back"));
    CHECK(machine.localRole() == RoleStandby);
    CHECK(machine.peerRole() == RoleMaster);
    CHECK(countSwitch(machine, MachineSideLocal, RoleMaster, RoleStandby, SwitchReasonConfig, 6000) == 1);
    CHECK(countSwitch(machine, MachineSidePeer, RoleStandby, RoleMaster, SwitchReasonConfig, 6000) == 1);

    StandbyMachine single;
    SysInfoTable sys;
    sys.serverMode = ServerModeSingle;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    sys.netMode = NumberField::of(NetModeDual);
    single.setSysInfo(sys);
    single.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main"));
    single.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back"));
    arm(single, 6000);
    CHECK(!single.redundancyEnabled());
    CHECK(single.localRole() == RoleMaster);
    CHECK(single.peerRole() == RoleUnknown);
    CHECK(countSwitch(single, MachineSidePeer, RoleStandby, RoleUnknown, SwitchReasonConfig, 6000) == 1);

    sys.fronterMode = NumberField::of(FronterModeDual);
    single.setSysInfo(sys);
    CHECK(single.redundancyEnabled());
    CHECK(single.peerRole() == RoleStandby);
    CHECK(countSwitch(single, MachineSidePeer, RoleUnknown, RoleStandby, SwitchReasonConfig, 6000) == 1);

    StandbyMachine invalid;
    invalid.setSysInfo(sys);
    sys.serverMode = ServerModeSingle;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    invalid.setSysInfo(sys);
    RtNodeInfo badLocal = makeNode(HostPropMaster, MainSlaveStatusMaster, "n-main");
    badLocal.doubleMainOrMainSlave = NumberField::of(9);
    invalid.setLocalNode(badLocal);
    invalid.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusStandby, "n-back"));
    arm(invalid, 6000);
    CHECK(invalid.pairStyle() == PairStyleInvalid);
    CHECK(invalid.redundancyEnabled());
    CHECK(invalid.localRole() == RoleMaster);
    CHECK(invalid.peerRole() == RoleStandby);
    CHECK(invalid.switchRecords().isEmpty());

    CHECK(bookOk(machine));
    CHECK(bookOk(single));
    CHECK(bookOk(invalid));
    return true;
}

bool testTimer()
{
    StandbyMachine idle;
    idle.tick(10);
    CHECK(idle.switchRecords().isEmpty());
    CHECK(idle.localRole() == RoleUnknown);
    CHECK(!idle.heartbeatTimerActive());

    StandbyMachine timed;
    CHECK(timed.startHeartbeatTimer());
    CHECK(timed.heartbeatTimerActive());
    CHECK(!timed.storesNodeAddress());
    CHECK(bookOk(timed));
    return true;
}

bool testSplitBrainGuards()
{
    // 1. Sticky Master：原优先主恢复后不会抢占现任主机，而是先以备机身份追平。
    StandbyMachine standbyNowMaster;
    standbyNowMaster.setStickyMaster(true);
    standbyNowMaster.setDeterministicTieBreak(true);
    standbyNowMaster.setSysInfo(dualSys("node_a"));
    standbyNowMaster.setLocalNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    standbyNowMaster.setPeerNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    standbyNowMaster.markHeartbeat(MachineSideLocal, 1000);
    standbyNowMaster.start(1000);
    CHECK(standbyNowMaster.localRole() == RoleMaster);
    CHECK(standbyNowMaster.localEpoch() == 1u);
    // node_a 恢复发心跳（自报备/未知），node_b 保持为主。
    standbyNowMaster.setPeerReportedRole(RoleUnknown, 0);
    standbyNowMaster.markHeartbeat(MachineSidePeer, 1200);
    standbyNowMaster.markHeartbeat(MachineSideLocal, 1200);
    standbyNowMaster.tick(1200);
    CHECK(standbyNowMaster.localRole() == RoleMaster);
    CHECK(standbyNowMaster.peerRole() == RoleStandby);

    // 重启的 node_a 收到 node_b(Master, epoch=1) 的心跳，进入备机而非抢主。
    StandbyMachine restartedA;
    restartedA.setStickyMaster(true);
    restartedA.setDeterministicTieBreak(true);
    restartedA.setSysInfo(dualSys("node_a"));
    restartedA.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    restartedA.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    restartedA.setPeerReportedRole(RoleMaster, 1u);
    restartedA.markHeartbeat(MachineSideLocal, 1200);
    restartedA.markHeartbeat(MachineSidePeer, 1200);
    restartedA.start(1200);
    CHECK(restartedA.localRole() == RoleStandby);
    CHECK(restartedA.peerRole() == RoleMaster);

    // 2. 双主冲突按（任期号优先，其次偏好与确定性字典序）立即分出唯一主机。
    StandbyMachine lowerEpochMaster;
    lowerEpochMaster.setStickyMaster(true);
    lowerEpochMaster.setDeterministicTieBreak(true);
    lowerEpochMaster.setSysInfo(dualSys("node_a"));
    lowerEpochMaster.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    lowerEpochMaster.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    lowerEpochMaster.markHeartbeat(MachineSideLocal, 1000);
    lowerEpochMaster.start(1000);
    CHECK(lowerEpochMaster.localRole() == RoleMaster);
    CHECK(lowerEpochMaster.localEpoch() == 1u);
    lowerEpochMaster.setPeerReportedRole(RoleMaster, 3u);
    lowerEpochMaster.markHeartbeat(MachineSideLocal, 1100);
    lowerEpochMaster.markHeartbeat(MachineSidePeer, 1100);
    lowerEpochMaster.tick(1100);
    CHECK(lowerEpochMaster.dualMasterConflictDetected());
    CHECK(lowerEpochMaster.localRole() == RoleStandby);
    CHECK(lowerEpochMaster.peerRole() == RoleMaster);

    // 3. 单向链路退让：即使是优先主，只要收得到对端却未见对端回执，立刻主动降备防双主。
    StandbyMachine oneWayMaster;
    oneWayMaster.setStickyMaster(true);
    oneWayMaster.setSysInfo(dualSys("node_a"));
    oneWayMaster.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    oneWayMaster.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    arm(oneWayMaster, 1000);
    CHECK(oneWayMaster.localRole() == RoleMaster);
    oneWayMaster.setPeerLinkBidirectional(false);
    oneWayMaster.markHeartbeat(MachineSideLocal, 1200);
    oneWayMaster.markHeartbeat(MachineSidePeer, 1200);
    oneWayMaster.tick(1200);
    CHECK(oneWayMaster.localRole() == RoleStandby);
    CHECK(oneWayMaster.peerRole() == RoleMaster);

    // 4. 外部见证点隔离防脑裂：对端失联且见证点不可达时，备机禁止升主，主机主动降备。
    StandbyMachine isolated;
    isolated.setStickyMaster(true);
    isolated.setWitnessState(true, false);
    isolated.setSysInfo(dualSys("node_a"));
    isolated.setLocalNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    isolated.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    isolated.markHeartbeat(MachineSideLocal, 1000);
    isolated.start(1000);
    CHECK(isolated.localRole() == RoleStandby);
    // 见证点恢复可达后才允许孤立节点升主。
    isolated.setWitnessState(true, true);
    isolated.markHeartbeat(MachineSideLocal, 1200);
    isolated.tick(1200);
    CHECK(isolated.localRole() == RoleMaster);
    // 运行中再次失联见证点且对端不在，主动降备。
    isolated.setWitnessState(true, false);
    isolated.markHeartbeat(MachineSideLocal, 1400);
    isolated.tick(1400);
    CHECK(isolated.localRole() == RoleStandby);

    // 5. 升主防抖确认（confirmMs）：对端超时未满 confirmMs 时维持备机，满后升主。
    StandbyMachine debounced;
    debounced.setHeartbeatTimeoutMs(1000);
    debounced.setRoleChangeConfirmMs(1500);
    debounced.setStickyMaster(true);
    debounced.setSysInfo(dualSys("node_a"));
    debounced.setLocalNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "node_b"));
    debounced.setPeerNode(makeNode(HostPropMaster, MainSlaveStatusUnknown, "node_a"));
    arm(debounced, 1000);
    CHECK(debounced.localRole() == RoleStandby);
    // 2200 ms 时对端已超时（1200 ms > 1000 ms），开始累计防抖计时，尚未升主。
    debounced.markHeartbeat(MachineSideLocal, 2200);
    debounced.tick(2200);
    CHECK(debounced.localRole() == RoleStandby);
    debounced.markHeartbeat(MachineSideLocal, 3600);
    debounced.tick(3600);
    CHECK(debounced.localRole() == RoleStandby);
    // 到达 2200 + 1500 = 3700 ms，满足确认窗口，正式升主。
    debounced.markHeartbeat(MachineSideLocal, 3700);
    debounced.tick(3700);
    CHECK(debounced.localRole() == RoleMaster);

    // 6. 确定性字典序兜底：DEFAULTMAINSERVER 空且 HOSTSLAVEPROP 相同，不落入双主，双方对称选出同一主。
    StandbyMachine tieA;
    StandbyMachine tieB;
    tieA.setDeterministicTieBreak(true);
    tieB.setDeterministicTieBreak(true);
    SysInfoTable noPref = dualSys("");
    tieA.setSysInfo(noPref);
    tieB.setSysInfo(noPref);
    tieA.setLocalNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "srv-alpha"));
    tieA.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "srv-beta"));
    tieB.setLocalNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "srv-beta"));
    tieB.setPeerNode(makeNode(HostPropStandby, MainSlaveStatusUnknown, "srv-alpha"));
    arm(tieA, 1000);
    arm(tieB, 1000);
    CHECK(tieA.localRole() == RoleMaster && tieA.peerRole() == RoleStandby);
    CHECK(tieB.localRole() == RoleStandby && tieB.peerRole() == RoleMaster);
    return true;
}

bool runCase(const char *name, bool (*fn)())
{
    g_case = name;
    if (!fn()) {
        fprintf(stderr, "CASE FAIL %s\n", name);
        return false;
    }
    printf("ok %s\n", name);
    return true;
}

} // namespace

int main(int argc, char **argv)
{
    arp::core::Cli cli("arp_standby_selftest_check", "用法：arp_standby_selftest_check [选项]");
    int exitCode = 0;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QCoreApplication app(argc, argv);
    (void)app;
    int failed = 0;
    if (!runCase("dual-path", testDualPath)) {
        failed += 1;
    }
    if (!runCase("node-failover", testNodeFailover)) {
        failed += 1;
    }
    if (!runCase("field-dual", testFieldDrivenDual)) {
        failed += 1;
    }
    if (!runCase("convergence", testConvergence)) {
        failed += 1;
    }
    if (!runCase("heartbeat", testHeartbeat)) {
        failed += 1;
    }
    if (!runCase("config-mode", testConfigAndMode)) {
        failed += 1;
    }
    if (!runCase("timer", testTimer)) {
        failed += 1;
    }
    if (!runCase("split-brain-guards", testSplitBrainGuards)) {
        failed += 1;
    }
    if (failed != 0) {
        fprintf(stderr, "%d failed\n", failed);
        return 1;
    }
    printf("arp_standby self-test passed\n");
    return 0;
}
