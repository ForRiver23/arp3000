#ifndef ARP_NETBUS_DUAL_NET_H
#define ARP_NETBUS_DUAL_NET_H

#include "arp/netbus/net_bus.h"

namespace arp {
namespace netbus {

// nb_tcp / nb_udp 的双通道状态。每个（总线, 平面）是一条链路，故障按链路记：同一平面上
// TCP 与 UDP 各自超时或断开。节点卡状态按平面汇总，只有该平面上已启用的总线都不可用时卡才坏。
// 不是规约类，也不对应新表。
class DualNetPath {
public:
    DualNetPath();

    static int keepaliveMissLimit();

    NetLayout layout() const;
    bool setLayout(NetLayout layout);
    bool layoutEnables(NetPlane plane) const;
    void setRole(int hostSlaveProp, int mainSlaveStatus);
    bool setUseFloatIp(int value);

    // 收到对端帧：保活计数清零。链路因传输原因故障、且套接字已连通、收过帧时自动恢复。
    bool noteHeard(BusKind bus, NetPlane plane);
    // 保活周期内没有收到帧：计数加一。返回 true 表示已达到超时上限，由调用方走 faultLink。
    bool missTick(BusKind bus, NetPlane plane);
    // 套接字连通状态。up 为 true 时尝试自动恢复；为 false 时只记录，故障由调用方走 faultLink。
    bool setOutbound(BusKind bus, NetPlane plane, bool up);
    bool outboundUp(BusKind bus, NetPlane plane) const;
    // 传输停止后回到内存模式的缺省：所有套接字视为已连通。
    void clearOutbound();
    // 唯一的故障入口：超时、套接字断开、人工切网都走这里。pinned 为人工切网，不会自动恢复。
    // 返回链路状态是否改变。
    bool faultLink(BusKind bus, NetPlane plane, bool pinned);
    bool recoverPlane(NetPlane plane);

    bool busPlaneUp(BusKind bus, NetPlane plane) const;
    bool isPinned(BusKind bus, NetPlane plane) const;
    bool linkUp(BusKind bus) const;
    // 发送掩码：逻辑可用且套接字已连通；高优先级帧在全部平面因保活超时故障时可借未钉住且出站连通的平面探测发送。
    void sendMask(BusKind bus, bool* useA, bool* useB, bool highPriority = false) const;
    DualNetStatus status() const;
    bool agrees() const;

private:
    struct Link {
        bool enabled;
        bool fault;
        bool pinned;
        bool outUp;
        bool heard;
        int missed;

        Link()
            : enabled(false)
            , fault(false)
            , pinned(false)
            , outUp(true)
            , heard(false)
            , missed(0) {
        }
    };

    static int slot(BusKind bus);
    static int planeIndex(NetPlane plane);
    Link* linkAt(BusKind bus, NetPlane plane);
    const Link* linkAt(BusKind bus, NetPlane plane) const;
    bool tryRecover(Link* candidate);
    void applyLayout();
    void recompute();

    NetLayout layout_;
    Link link_[2][2];
    bool nodeFault_[2];
    int hostSlaveProp_;
    int mainSlaveStatus_;
    bool roleSet_;
    int ifUseFloatIp_;
    int card1_;
    int card2_;
    int card1Yx_;
    int card2Yx_;
    int aUsing_;
    int bUsing_;
    int aNetYx_;
    int bNetYx_;
    int bDouble_;
    int doubleNet_;
    int netMode_;
    bool nodeLink_;
};

}  // namespace netbus
}  // namespace arp

#endif
