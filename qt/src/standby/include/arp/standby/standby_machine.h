#ifndef ARP_STANDBY_MACHINE_H
#define ARP_STANDBY_MACHINE_H

// NS3000 的启动关系是：先有 netbus 管理，再建立 TCP 总线和 UDP 总线，
// 然后由实时库进程拉起业务。
// 本模块不实现 netbus，也不实现 TCP/UDP 总线，只维护主备角色和双网状态。
// 心跳不新增报文表。模块内计时器只保存时间戳，不保存地址。

#include "arp/standby/standby_types.h"

#include <QElapsedTimer>
#include <QObject>
#include <QTimerEvent>
#include <QVector>

namespace arp {
namespace standby {

class StandbyMachine : public QObject {
public:
    explicit StandbyMachine(QObject *parent = nullptr);

    // 心跳超时，单位毫秒。小于等于 0 的设置被忽略。默认 3000。
    void setHeartbeatTimeoutMs(int timeoutMs);
    qint64 heartbeatTimeoutMs() const;

    // 非抢占粘滞主备（Sticky Master）：现任主机保持主权，故障恢复的原优先主先进入备机追平断面与数据。
    // 默认关闭以兼容单机表驱动单元测试；产品双机节点 StandbyPairNode 默认开启。
    void setStickyMaster(bool enabled);
    bool stickyMaster() const;

    // 当 DEFAULTMAINSERVER 与 HOSTSLAVEPROP 均无法分出唯一偏好时，按节点名字典序确定性兜底选主，
    // 防止两端同判双主进而全站无主。产品节点默认开启。
    void setDeterministicTieBreak(bool enabled);
    bool deterministicTieBreak() const;

    // 备机发现对端超时后需持续确认这么久才升主（防抖），单位毫秒；默认 0。
    void setRoleChangeConfirmMs(qint64 confirmMs);
    qint64 roleChangeConfirmMs() const;

    // 升主后的最短驻留时长（毫秒），避免网络抖动时高频来回翻转（双主冲突或本机失效除外）；默认 0。
    void setMinDwellMs(qint64 dwellMs);
    qint64 minDwellMs() const;

    // 喂入对端心跳中声明的运行角色与任期号，用于非抢占保持与双主冲突即时降级。
    void setPeerReportedRole(Role role, quint32 epoch);
    // 喂入心跳回执判定的链路双向性：为假表示本机收得到对端，但对端收不到本机（单向防火墙/断链）。
    void setPeerLinkBidirectional(bool bidirectional);
    // 喂入外部见证点探测状态：configured 为真且 reachable 为假时，本机孤立禁止升主（运行主主动降备）。
    void setWitnessState(bool configured, bool reachable);
    // 喂入进程级随机仲裁令牌：节点名与 abFlag 完全相同时作为二次裁决依据，防止双方永久双主。
    void setTieBreakNonces(quint64 localNonce, quint64 peerNonce);

    // 本机当前主备任期号（每次升主或双主冲突胜出时递增）。
    quint32 localEpoch() const;
    bool dualMasterConflictDetected() const;

    void setLocalNode(const RtNodeInfo &info);
    void setPeerNode(const RtNodeInfo &info);
    void setSysInfo(const SysInfoTable &info);
    void setLocalCommPort(const CfgCommPort &port);
    void setPeerCommPort(const CfgCommPort &port);
    void setLocalUnit(const RtUnitInfo &unit);
    void setPeerUnit(const RtUnitInfo &unit);
    void setDiaodu(const CfgDiaodu &diaodu);

    // 只刷新一侧的心跳时间戳，不携带地址，也不立即重算角色。
    // 重算发生在 start、tick，以及节点、系统、端口、调度配置变化时。
    void markHeartbeat(MachineSide side, qint64 nowMs);

    // 实时库拉起本模块后调用。此时才开始产生切换记录。
    void start(qint64 nowMs);

    // 由外部周期或本模块计时器调用。未 start 时不改变角色。
    void tick(qint64 nowMs);

    // 启动 QObject 计时器，按超时时间的三分之一周期给本机打点并 tick（使用单调时钟）。
    // 没有 QCoreApplication 时返回 false。对端仍要由调用方 markHeartbeat。
    bool startHeartbeatTimer();
    bool heartbeatTimerActive() const;

    Role localRole() const;
    Role peerRole() const;
    LinkState netState(MachineSide side, NetPlane plane) const;
    NetPicture netPicture(MachineSide side, NetPlane plane) const;

    // 是否按双网裁决。BDOUBLENET、装置 DOUBLENET、NETMODE、BOUNDNET 绑 B 都会打开。
    // 双网时 A 或 B 任一在线即可维持角色，不能只看 A 网。
    bool dualNetEnabled(MachineSide side) const;
    CarryPlane carryingPlane(MachineSide side) const;

    // 写回 RTNODEINFO.MAINSLAVESTATUS 的取值。双主冲突和未知都返回 0。
    int suggestedMainSlaveStatus(MachineSide side) const;

    // 按正在承载的网络选择端口网段。A 用主端口，B 用备端口。角色未定时空。
    NumberField activePortInsectId(MachineSide side) const;
    NumberField activeUnitPort(MachineSide side) const;
    NumberField activeChannelUsingYx(MachineSide side) const;
    NumberField activeStationId(MachineSide side) const;

    QVector<SwitchRecord> switchRecords() const;
    RtNodeInfo localNode() const;
    RtNodeInfo peerNode() const;
    RtUnitInfo localUnit() const;
    RtUnitInfo peerUnit() const;
    CfgCommPort localCommPort() const;
    CfgCommPort peerCommPort() const;

    // 本模块保存的节点地址是否非空。正常路径始终为 false。
    bool storesNodeAddress() const;

    bool redundancyEnabled() const;
    PairStyle pairStyle() const;

protected:
    void timerEvent(QTimerEvent *event) override;

private:
    struct NodeRuntime {
        RtNodeInfo info;
        bool seeded;
        bool wasUp;
        bool hasFall;
        SwitchReason fallReason;
        qint64 lastHeartbeatMs;
        Role role;

        NodeRuntime()
            : seeded(false)
            , wasUp(false)
            , hasFall(false)
            , fallReason(SwitchReasonNode)
            , lastHeartbeatMs(-1)
            , role(RoleUnknown)
        {
        }
    };

    void assignNode(NodeRuntime &slot, const RtNodeInfo &info);
    void assignPort(CfgCommPort &slot, bool &present, const CfgCommPort &port);
    void assignUnit(RtUnitInfo &slot, bool &present, const RtUnitInfo &unit);
    void evaluate(qint64 nowMs);
    void assignRole(NodeRuntime &slot, MachineSide side, Role role, SwitchReason reason, qint64 nowMs);

    bool nicUsable(MachineSide side) const;
    bool heartbeatFresh(const NodeRuntime &node, qint64 nowMs) const;
    bool sideUp(MachineSide side, qint64 nowMs) const;
    SwitchReason downReason(MachineSide side, qint64 nowMs) const;
    int preferredSide() const;
    int tieBreakSide() const;
    SwitchReason recoveryOrConfig(bool localUp, bool peerUp) const;
    NumberField insectForPlane(MachineSide side, NetPlane plane) const;

    NodeRuntime &runtime(MachineSide side);
    const NodeRuntime &runtime(MachineSide side) const;
    const CfgCommPort *portOf(MachineSide side) const;
    const RtUnitInfo *unitOf(MachineSide side) const;

    StandbyMachine(const StandbyMachine &) = delete;
    StandbyMachine &operator=(const StandbyMachine &) = delete;

    NodeRuntime m_local;
    NodeRuntime m_peer;
    SysInfoTable m_sys;
    CfgCommPort m_localPort;
    CfgCommPort m_peerPort;
    RtUnitInfo m_localUnit;
    RtUnitInfo m_peerUnit;
    CfgDiaodu m_diaodu;
    bool m_hasLocalPort;
    bool m_hasPeerPort;
    bool m_hasLocalUnit;
    bool m_hasPeerUnit;
    bool m_hasDiaodu;
    bool m_started;
    bool m_hasEval;
    qint64 m_timeoutMs;
    qint64 m_nowMs;
    int m_timerId;
    QElapsedTimer m_timerClock;
    bool m_stickyMaster;
    bool m_deterministicTieBreak;
    qint64 m_confirmMs;
    qint64 m_minDwellMs;
    Role m_peerReportedRole;
    quint32 m_peerReportedEpoch;
    bool m_peerLinkBidirectional;
    bool m_witnessConfigured;
    bool m_witnessReachable;
    quint32 m_localEpoch;
    qint64 m_masterSinceMs;
    qint64 m_promotePendingSinceMs;
    bool m_dualMasterConflict;
    quint64 m_localTieNonce;
    quint64 m_peerTieNonce;
    QVector<SwitchRecord> m_records;
};

} // namespace standby
} // namespace arp

#endif
