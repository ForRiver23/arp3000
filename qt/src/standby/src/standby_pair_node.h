#ifndef ARP_STANDBY_STANDBY_PAIR_NODE_H
#define ARP_STANDBY_STANDBY_PAIR_NODE_H

// 主备节点：StandbyMachine 的判定接在 netbus 真实传输上。
// 两个节点各自是一个进程，各有一个实时库段。心跳与断面同步都走 TCP 总线，
// 双网两个平面各发一份，接收端去重。心跳带上角色与两张网卡的状态，供对端判定。
// 命令通过本节点的实时库命令队列进来，用于切断或恢复某一平面（自检用）。

#include "standby_machine.h"

#include "arp/netbus/net_bus.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace standby {

// 本节点命令队列里 CTRLSIGNALID 的取值。Stop 让节点正常退出并释放实时库段：
// Linux 上被强制结束的节点会留下 System V 段，自检收尾用它而不是 kill。
enum PairCommand {
    PairCommandCutA = 1,
    PairCommandConnectA = 2,
    PairCommandCutB = 3,
    PairCommandConnectB = 4,
    PairCommandStop = 5
};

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
    // 断面同步的点数：遥测、遥信、遥脉各 points 个，ID 为 1..points。
    int points = 0;
    QString statusFile;
    qint64 runForMs = 0;
};

class StandbyPairNode {
public:
    explicit StandbyPairNode(const PairNodeOptions &options);
    ~StandbyPairNode();

    // 启动并循环运行，返回进程退出码。
    int run();

private:
    bool setupRealtime();
    void setupMachine();
    void startNetwork();
    void handleCommands();
    void updateCards();
    void sendHeartbeat();
    void receiveMessages(qint64 nowMs);
    void publishSnapshot();
    void applySnapshot(const QByteArray &payload);
    void writeStatus();

    PairNodeOptions m_options;
    StandbyMachine m_machine;
    netbus::NetBus m_bus;
    RtNodeInfo m_localInfo;
    RtNodeInfo m_peerInfo;
    bool m_started;
    bool m_peerSeen;
    qint64 m_lastHeartbeatMs;
    qint64 m_lastSyncMs;
    QString m_lastStatusKey;
    int m_card1;
    int m_card2;
    // 本机网卡是否被命令切断（自检模拟网卡故障）。
    bool m_cutA;
    bool m_cutB;
    // 收到停止命令后主循环退出。
    bool m_stopRequested;
};

}  // namespace standby
}  // namespace arp

#endif
