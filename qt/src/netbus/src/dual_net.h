#ifndef ARP_NETBUS_DUAL_NET_H
#define ARP_NETBUS_DUAL_NET_H

#include "arp/netbus/net_bus.h"

namespace arp {
namespace netbus {

// nb_tcp / nb_udp 的双通道状态。不是规约类，也不对应新表。
class DualNetPath {
public:
    DualNetPath();

    static int keepaliveMissLimit();

    NetLayout layout() const;
    bool setLayout(NetLayout layout);
    void setRole(int hostSlaveProp, int mainSlaveStatus);
    bool setUseFloatIp(int value);

    bool keepalive(BusKind bus, NetPlane plane);
    int tick(BusKind bus);
    bool failPlane(NetPlane plane);
    bool recoverPlane(NetPlane plane);

    bool busPlaneUp(BusKind bus, NetPlane plane) const;
    bool linkUp(BusKind bus) const;
    void sendMask(BusKind bus, bool* useA, bool* useB) const;
    DualNetStatus status() const;
    bool agrees() const;

private:
    struct Link {
        bool enabled;
        bool fault;
        int missed;

        Link()
            : enabled(false)
            , fault(false)
            , missed(0) {
        }
    };

    static int slot(BusKind bus);
    static int planeIndex(NetPlane plane);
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
