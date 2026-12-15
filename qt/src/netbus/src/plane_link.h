#ifndef ARP_NETBUS_PLANE_LINK_H
#define ARP_NETBUS_PLANE_LINK_H

#include "arp/netbus/net_bus.h"
#include "frame_codec.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QObject>

class QTcpServer;
class QTcpSocket;
class QUdpSocket;

namespace arp {
namespace netbus {

// 链路向上层报告的事件，由 NetTransport 实现。
class PlaneLinkSink {
public:
    virtual ~PlaneLinkSink() {}
    virtual void onLinkFrame(BusKind bus, NetPlane plane, const Frame& frame) = 0;
    // 出站套接字的连通状态变化：up 为 false 表示连接失败或断开。
    virtual void onLinkOutbound(BusKind bus, NetPlane plane, bool up) = 0;
};

// 一个（总线, 平面）的真实链路，只负责字节与套接字。帧的解释、去重、故障判定都在上层。
//   TCP：QTcpServer 监听本端地址端口，接收对端主动建立的连接，从中读帧。
//        本端另用一条 QTcpSocket 主动连对端，只用来发帧。两端各自向对方建一条出站连接，
//        两个方向互不影响，一条连接断了不牵连另一条。
//   UDP：QUdpSocket 绑定本端地址端口，收发都走这一个套接字。
// 本类不做故障判定：是否切网由上层的保活与出站状态决定。
class PlaneLink : public QObject {
public:
    PlaneLink(BusKind bus, NetPlane plane, PlaneLinkSink* sink);
    ~PlaneLink();

    PlaneLink(const PlaneLink&) = delete;
    PlaneLink& operator=(const PlaneLink&) = delete;

    // 打开：TCP 开始监听并发起出站连接，UDP 绑定本端地址。任一步失败返回 false 且不保留套接字。
    bool open(const PlaneAddress& address);
    void setAuthSecret(const QByteArray& secret);
    void setHeartbeatMs(int heartbeatMs);
    // 关闭全部套接字，不向上层报告。上层自己判定故障。
    void close();
    bool isOpen() const;
    bool outboundUp() const;
    // TCP 出站未连通时重新发起连接；UDP 无操作。
    void retry();
    // 写出一帧。highPriority 为真（心跳与高优先级信令）预留独立缓冲余量，避免被大流量同步阻塞。
    // 出站未连通、或积压超过上限时返回 false。
    bool send(const QByteArray& bytes, bool highPriority = false);

private:
    void reportOutbound(bool up);
    void closeSockets();
    void onNewConnection();
    void onInboundReady(QTcpSocket* socket);
    void onDatagrams();
    void forgetInbound(QTcpSocket* socket);
    void evictIdleInbound();
    void evictOldestInbound();

    BusKind m_bus;
    NetPlane m_plane;
    PlaneLinkSink* m_sink;
    bool m_open;
    bool m_outboundUp;
    QHostAddress m_local;
    QHostAddress m_peer;
    quint16 m_peerPort;
    QTcpServer* m_server;
    QTcpSocket* m_outbound;
    QUdpSocket* m_udp;
    bool m_connecting;
    QElapsedTimer m_connectClock;
    bool m_stalled;
    // 出站源地址绑定失败过（只记第一次的告警，绑定成功后复位）。
    bool m_bindFailed;
    QElapsedTimer m_stallClock;
    QElapsedTimer m_inboundClock;
    int m_heartbeatMs;
    quint64 m_nextAcceptOrder;
    struct InboundBuffer {
        QByteArray data;
        int offset;
        qint64 lastActiveMs;
        quint64 acceptOrder;

        InboundBuffer() : offset(0), lastActiveMs(0), acceptOrder(0) {}
    };

    // 入站连接及其尚未拼完整的字节（按读偏移推进，避免逐帧 remove(0) 导致 O(n^2) 搬移）。
    QHash<QTcpSocket*, InboundBuffer> m_inbound;
    QByteArray m_authSecret;
};

}  // namespace netbus
}  // namespace arp

#endif
