#ifndef ARP_NETBUS_NET_TRANSPORT_H
#define ARP_NETBUS_NET_TRANSPORT_H

#include "arp/netbus/net_bus.h"
#include "frame_codec.h"
#include "plane_link.h"

#include <QObject>

class QTimer;

namespace arp {
namespace netbus {

// 传输层上报给 NetBus 的事件，由 NetBus 内部实现。
class TransportListener {
public:
    virtual ~TransportListener() {}
    virtual void onTransportFrame(BusKind bus, NetPlane plane, const Frame& frame) = 0;
    virtual void onTransportOutbound(BusKind bus, NetPlane plane, bool up) = 0;
    // 每个保活周期调用一次，由上层推进该总线的保活计数。
    virtual void onKeepaliveTick(BusKind bus) = 0;
};

// 管理 TCP、UDP 各两个平面共四条 PlaneLink。定时器每个保活周期做三件事：
// 推进保活计数、对未连通的 TCP 出站补连、对已连通的出站发心跳。
// 心跳不看逻辑故障状态：只要套接字通着就发，对端才能据此判断本端恢复。
class NetTransport : public QObject, public PlaneLinkSink {
public:
    explicit NetTransport(TransportListener* listener);
    ~NetTransport();

    NetTransport(const NetTransport&) = delete;
    NetTransport& operator=(const NetTransport&) = delete;

    // 打开某个平面的 TCP 与 UDP 链路。任一条失败时两条都关闭并返回 false。
    bool openPlane(NetPlane plane, const PlaneAddress& address);
    void setAuthSecret(const QByteArray& secret);
    void closePlane(NetPlane plane);
    void startTimer(int heartbeatMs);
    // 停定时器、关全部套接字。之后不再回调上层。
    void stop();

    bool send(BusKind bus, NetPlane plane, const QByteArray& frame, bool highPriority = false);
    bool outboundUp(BusKind bus, NetPlane plane) const;

    void onLinkFrame(BusKind bus, NetPlane plane, const Frame& frame) override;
    void onLinkOutbound(BusKind bus, NetPlane plane, bool up) override;

private:
    static int busIndex(BusKind bus);
    static int planeIndex(NetPlane plane);
    PlaneLink* linkAt(BusKind bus, NetPlane plane) const;
    void onTick();

    TransportListener* m_listener;
    PlaneLink* m_links[2][2];
    QTimer* m_timer;
    bool m_stopped;
    QByteArray m_authSecret;
};

}  // namespace netbus
}  // namespace arp

#endif
