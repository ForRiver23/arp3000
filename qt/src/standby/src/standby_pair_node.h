#ifndef ARP_STANDBY_STANDBY_PAIR_NODE_H
#define ARP_STANDBY_STANDBY_PAIR_NODE_H

// 主备节点：StandbyMachine 的判定接在 netbus 真实传输上。
// 两个节点各自是一个进程，各有一个实时库段。心跳与断面同步都走 TCP 总线，
// 双网两个平面各发一份，接收端去重。心跳带上角色与两张网卡的状态，供对端判定。
// 命令通过本节点的实时库命令队列进来，用于切断或恢复某一平面（自检用）。

#include "event_sync.h"
#include "image_sync.h"
#include "modify_log_store.h"
#include "modify_sync.h"
#include "node_info_writer.h"
#include "standby_machine.h"
#include "state_relay.h"

#include "arp/dbmodify/dbmodifyserver.h"
#include "arp/netbus/net_bus.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QString>
#include <QStringList>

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
    PairCommandCommitTestModify = 7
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
    // --db-config、--peer-name、--bus-name，每个都是「--名字 值」；--attach 不带值。
    // 不认识的参数跳过（自检自己的参数）。
    static PairNodeOptions optionsFromArguments(const QStringList &arguments);

    // 产品程序用：SIGTERM、SIGINT（Windows 上还有 SIGBREAK）让主循环正常收尾（写段头角色 0、关库），不被直接杀掉。
    static void stopOnSignals();
    // 启动并循环运行，返回进程退出码：0 正常退出，2 实时库段建不起来（附着时是等不到），
    // kNodeExitNetworkUnavailable 网络平面打不开。
    int run();

private:
    bool setupRealtime();
    void setupMachine();
    bool startNetwork();
    void handleCommands(qint64 nowMs);
    void updateCards(qint64 nowMs);
    void sendHeartbeat();
    void receiveMessages(qint64 nowMs);
    void followRole();
    // 把判定结果写进实时库段头（scada 读）：主写主，其余（未定、备、双主）都写备，免得两边都出事件。
    void publishRole();
    void writeNodeInfo(qint64 nowMs);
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
    dbmodify::DbModifyServer m_modifyServer;
    ModifySync m_modify;
    // 给了 --db-config 时日志落库，重启后从库里装回。
    ModifyLogStore m_modifyStore;
    // RTNODEINFO 写回、改库日志落库、事件复制各用一条独立连接，互不因单个子系统故障断连而互相影响。
    arp::db::Database m_nodeInfoDb;
    arp::db::Database m_modifyDb;
    arp::db::Database m_eventDb;
    // 事件行复制与确认对账（库到库），人机请求转发与人工状态同步（实时库到实时库）。
    EventSync m_events;
    StateRelay m_relay;
    // 最近一次 dbsync::resolveNodeRoles 的结果：一主一备都判清了、本机是判定出的主。
    bool m_rolesResolved;
    bool m_localPrimary;
    QString m_lastCommitError;
    NodeInfoWriter m_nodeInfo;
    // 对端心跳最近一次到达的时刻与它报的网卡状态，写回对端那一行用。
    qint64 m_lastPeerHeartbeatMs;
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
    // 本机真实网卡状态轮询时间戳与结果（非回环地址按系统网卡 UP/RUNNING 判定）。
    qint64 m_lastCardPollMs;
    bool m_nicUpA;
    bool m_nicUpB;
    // 本机网卡是否被命令切断（自检模拟网卡故障）。
    bool m_cutA;
    bool m_cutB;
    // 收到停止命令后主循环退出。
    bool m_stopRequested;
    // 命令队列的只读游标：节点只认 controlStep 为 kNodeCommandStep 的命令。
    rtdb::QueueCursor m_commandCursor;
    // 已经写进段头的节点角色，-1 表示还没写。
    int m_publishedRole;
};

}  // namespace standby
}  // namespace arp

#endif
