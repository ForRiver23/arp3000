#ifndef ARP_STANDBY_STANDBY_PAIR_NODE_H
#define ARP_STANDBY_STANDBY_PAIR_NODE_H

// 主备节点：StandbyMachine 的判定接在 netbus 真实传输上。
// 两个节点各自是一个进程，各有一个实时库段。心跳同时经 UDP+TCP 优先通道发出（携带角色、双网卡、
// 任期号与双向回执序号，用于非抢占粘滞主备、双主冲突收敛与单向断链退让），业务同步走 TCP 总线。
// 阻塞型数据库读写（RTNODEINFO、改库日志落库、事件复制）、系统网卡轮询与外部见证探测均在后台
// 工作线程执行，不阻塞 20 ms 主备心跳与状态机主循环。

#include "event_sync.h"
#include "image_sync.h"
#include "modify_sync.h"
#include "node_info_writer.h"
#include "sign_sync.h"
#include "arp/standby/standby_machine.h"
#include "state_relay.h"

#include "arp/dbmodify/modify_server.h"
#include "arp/netbus/net_bus.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>
#include <vector>

namespace arp {
namespace standby {

// 本节点命令队列里 CTRLSIGNALID 的取值。Stop 让节点正常退出并释放实时库段：
// Linux 上被强制结束的节点会留下 System V 段，自检收尾用它而不是 kill。
enum PairCommand {
    PairCommandCutA = 1,
    PairCommandConnectA = 2,
    PairCommandCutB = 3,
    PairCommandConnectB = 4,
    PairCommandStop = 5,
    // 自检用：备机丢掉接下来的 5 个断面同步数据帧，验证缺号请求与重发。
    PairCommandDropSyncFrames = 6,
    // 自检用：本机提交一批合成的在线改库（只进改库日志，不改任何配置表）。
    // SETTINGVALUE 是明细条数（1 到 500），OPERTYPE 是每条 CONTENTAFTER 的字符数（0 到 1024）。
    PairCommandCommitTestModify = 7,
    // 自检用：丢弃所有入站总线报文但仍继续发出心跳，模拟单向防火墙阻断（对端->本机不通）。
    PairCommandDropInbound = 8,
    PairCommandRestoreInbound = 9
};

// 节点进程的退出码：网络平面打不开（本端端口被占用等）。自检据此换一段端口重试。
const int kNodeExitNetworkUnavailable = 3;

// 发给节点自己的命令（PairCommand）在命令队列里的 controlStep。节点用只读游标读命令队列，
// 只认这个阶段值；scada 取走它们时按未知阶段忽略（遥控阶段是 1 到 3）。
const std::int64_t kNodeCommandStep = 100;

struct PairNodeOptions {
    QString instance;
    QString nodeName;
    // 主机偏好的节点名，写入 SYSINFOTABLE.DEFAULTMAINSERVER。两个节点取同一个值。
    QString masterNodeName;
    // 本节点与对端的主备偏好，取 HostPropMaster 或 HostPropStandby。
    int hostSlaveProp = 0;
    int peerHostSlaveProp = 0;
    // 双网两个平面的回环端口。TCP 与 UDP 在同一平面共用端口号。
    int localPortA = 0;
    int peerPortA = 0;
    int localPortB = 0;
    int peerPortB = 0;
    // 断面同步的点数：遥测、遥信、遥脉各 points 个，ID 为 1..points（自检用）。
    // 下面三张表不全为空时按它们同步，points 只决定自检自己建段的容量。
    int points = 0;
    // 断面同步的点号（产品程序从配置库点表 RTANALOG、RTDIGITAL、RTPOWER 取，node_config.h）。
    std::vector<qint64> analogIds;
    std::vector<qint64> digitalIds;
    std::vector<qint64> powerIds;
    // 两个平面的本机与对端地址（产品程序从 RTNODEINFO.NODEIP1、NODEIP2 取）。
    // 空串用本机回环（自检）。
    QString localAddressA;
    QString peerAddressA;
    QString localAddressB;
    QString peerAddressB;
    // 为假时只走 A 网：库里没有配 B 网地址。
    bool planeB = true;
    QString statusFile;
    // 数据库配置（ini）。给出时把判定结果写回 RTNODEINFO 的本机与对端两行（按 NODENAME）。
    QString dbConfig;
    // 对端节点名（RTNODEINFO.NODENAME），写回对端那一行用。
    QString peerName;
    // 为真时附着 arp_rtdbmng 已经建好的实时库段（产品部署，与 scada 共用）；为假时节点自己建段（自检）。
    bool attachRealtime = false;
    // 为真时允许经实时库命令队列执行自检控制命令（断网、停机、丢同步帧、写测试改库）；
    // 产品程序 arp_standby 始终为假，避免运行时暴露故障注入入口。
    bool allowTestCommands = false;
    // 非抢占粘滞主备（Sticky Master）：默认开启，避免故障恢复的原优先主立即抢权引发二次震荡与丢数。
    bool stickyMaster = true;
    // 备机升主防抖确认时长（毫秒）；0 表示立即按心跳超时升主（供快速自检）。
    qint64 roleChangeConfirmMs = 0;
    // 外部见证 TCP 探测地址列表（每项 host:port 或 [ipv6]:port），非空时用于孤岛隔离防脑裂。
    QStringList witnessEndpoints;
    // 本地配置缓存路径（JSON，不含口令），由 arp_standby 在启动时写/回退读。
    QString configCachePath;
    // netbus 上本节点登记的进程名，两个节点取同一个值。接收端只投递给本机登记过的进程名，
    // 所以同一台机器上的另一对节点（比如并行跑的另一个自检）即使误连到本端端口，报文也被丢弃。
    QString busName = QStringLiteral("standby_node");
    // 启动后等不到对端心跳时最多等这么久就开始独自裁决（毫秒）。
    qint64 startWaitMs = 2000;
    qint64 runForMs = 0;
};

class StandbyPairNode {
public:
    explicit StandbyPairNode(const PairNodeOptions &options);
    ~StandbyPairNode();

    // 自检的节点子进程共用的参数解析：--instance、--name、--master-name、--host-prop、--peer-prop、
    // --port-local-a、--port-peer-a、--port-local-b、--port-peer-b、--points、--status-file、
    // --db-config、--peer-name、--bus-name、--start-wait-ms、--confirm-ms、--witness；
    // --attach、--no-sticky 不带值。不认识的参数跳过（自检自己的参数）。
    static PairNodeOptions optionsFromArguments(const QStringList &arguments);

    // 产品程序用：SIGTERM、SIGINT（Windows 上还有 SIGBREAK）让主循环正常收尾（fail-safe 写备、关库），不被直接杀掉。
    static void stopOnSignals();
    // 启动并循环运行，返回进程退出码：0 正常退出，2 实时库段建不起来（附着时是等不到），
    // kNodeExitNetworkUnavailable 网络平面打不开。
    int run();

private:
    struct ModifySharedState;
    class AsyncWorker;

    bool setupRealtime();
    void setupMachine();
    bool startNetwork();
    void handleCommands(qint64 nowMs);
    void updateCards();
    void sendHeartbeat();
    void receiveMessages(qint64 nowMs);
    void processHeartbeatPayload(const QByteArray &payload, qint64 nowMs);
    void updateLinkBidirectionality(qint64 nowMs);
    void followRole();
    // 把判定结果与单调时钟租约写进实时库段头（scada/front 读）：主写主，其余一律 fail-safe 写备。
    void publishRole(qint64 nowMs);
    void enqueueNodeInfo(qint64 nowMs);
    void syncWorkerState();
    void writeStatus(qint64 nowMs);
    bool peerAlive(qint64 nowMs) const;
    void updateModifyRoles(qint64 nowMs);
    void commitTestModify(const rtdb::CommandValue &command, qint64 nowMs);
    // 在线改库提交的入口：日志还没从库里装回时拒绝，避免与库里已有的版本冲突。
    dbmodify::CommitResult commitModify(const dbmodify::OnlineModifyBatch &batch, qint64 nowMs);

    PairNodeOptions m_options;
    StandbyMachine m_machine;
    netbus::NetBus m_bus;
    ImageSync m_sync;
    // 在线改库日志（内存）与它的双机同步。m_modify 持有 m_modifyServer 的指针，声明在它后面。
    // 主线程与后台工作线程共享同一份 m_modifyServer，经 m_modifyShared 串行化状态变更与落库。
    dbmodify::ModifyServer m_modifyServer;
    ModifySync m_modify;
    std::unique_ptr<ModifySharedState> m_modifyShared;
    StateRelay m_relay;
    // 后台工作线程：承载全部阻塞数据库读写（RTNODEINFO、改库落库、事件复制）、NIC 查询与见证探测。
    std::unique_ptr<AsyncWorker> m_worker;
    // 最近一次 dbsync::resolveNodeRoles 的结果：一主一备都判清了、本机是判定出的主。
    bool m_rolesResolved;
    bool m_localPrimary;
    QString m_lastCommitError;
    // 后台线程回传的落库/节点表/事件复制快照状态（供主循环状态文件与提交通道查询）。
    bool m_modifyStoreEnabled;
    bool m_modifyStoreReady;
    qint64 m_modifyLoadedVersion;
    qint64 m_modifyPersistedVersion;
    int m_modifyStoreWrites;
    int m_modifyStoreRuntimeLoads;
    int m_modifyStoreFailures;
    qint64 m_modifyStoreLastFlushUs;
    QString m_modifyStoreError;
    int m_nodeInfoWrites;
    int m_nodeInfoFailures;
    EventSyncStats m_eventStats;
    SignSyncStats m_signStats;
    // 对端心跳最近一次到达的时刻、序号与网卡状态，以及双向链路确认时间戳。
    qint64 m_lastPeerHeartbeatMs;
    qint64 m_firstPeerHeartbeatMs;
    qint64 m_lastBidirectionalAckMs;
    quint64 m_localHeartbeatSeq;
    quint64 m_lastPeerHeartbeatSeq;
    quint64 m_lastAckedLocalSeq;
    bool m_peerLinkBidirectional;
    bool m_witnessReachable;
    int m_peerCard1;
    int m_peerCard2;
    // 断面同步当前按哪个角色工作（Role），与判定结果不同时切换。
    int m_syncRole;
    qint64 m_lastStatusMs;
    RtNodeInfo m_localInfo;
    RtNodeInfo m_peerInfo;
    bool m_started;
    bool m_peerSeen;
    qint64 m_lastHeartbeatMs;
    QString m_lastStatusKey;
    int m_card1;
    int m_card2;
    bool m_nicUpA;
    bool m_nicUpB;
    // 本机网卡与入站是否被自检命令切断（模拟网卡故障或单向防火墙）。
    bool m_cutA;
    bool m_cutB;
    bool m_dropInbound;
    // 收到停止命令后主循环退出。
    bool m_stopRequested;
    // 命令队列的只读游标：节点只认 controlStep 为 kNodeCommandStep 的命令。
    rtdb::QueueCursor m_commandCursor;
    bool m_commandCursorReady;
    // 已经写进段头的节点角色、任期号与最近一次租约刷新时间。
    int m_publishedRole;
    quint32 m_publishedEpoch;
    qint64 m_lastRoleLeaseMs;
    // 本机断面同步单调纪元及进程级随机仲裁令牌。
    quint64 m_lastSyncEpoch;
    quint64 m_localTieNonce;
    quint64 m_peerTieNonce;
    QVector<quint64> m_retiredPeerNonces;
    quint64 m_pointTablesRevision;
};

}  // namespace standby
}  // namespace arp

#endif
