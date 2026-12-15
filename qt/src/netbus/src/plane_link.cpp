#include "plane_link.h"

#include <QAbstractSocket>
#include <QList>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>

namespace arp {
namespace netbus {

namespace {

// 出站积压超过这个值就不再写普通大流量帧，避免对端不读时内存无限增长。
// 心跳与高优先级控制帧预留额外 256 KB 余量，不被断面同步突发饿死。
const qint64 kMaxPendingBytes = 1024 * 1024;
const qint64 kMaxPriorityPendingBytes = kMaxPendingBytes + 256 * 1024;
const int kMaxPort = 65535;
// 入站连接数、单连接 TCP 读缓冲背压窗口、单次分块读取量，以及解完完整帧后的半帧残留上限。
const int kMaxInboundConnections = 8;
const qint64 kInboundReadBufferBytes = 1024 * 1024;
const qint64 kInboundReadChunkBytes = 64 * 1024;
const int kMaxPartialFrameBytes = kFrameHeaderBytes + kFrameMaxBodyBytes + kFrameHmacBytes;
const int kInboundCompactThreshold = 16 * 1024;
// TCP 建连超时、出站拥塞超时与入站最小静默淘汰时长：半开死连主动断开重建/驱逐。
const qint64 kConnectTimeoutMs = 3000;
const qint64 kStallTimeoutMs = 2000;
const qint64 kMinInboundIdleTimeoutMs = 3000;
const int kInboundIdleHeartbeatMultiple = 6;

bool samePeerHost(const QHostAddress& actual, const QHostAddress& expected) {
    const QHostAddress::ConversionMode mode =
        QHostAddress::ConvertV4MappedToIPv4 | QHostAddress::ConvertLocalHost;
    return actual.isEqual(expected, mode);
}

bool shouldBindLocal(const QHostAddress& local) {
    return !local.isNull() && local != QHostAddress::Any && local != QHostAddress::AnyIPv4 &&
           local != QHostAddress::AnyIPv6;
}

// Qt 5.15 起用 errorOccurred 代替同名的 QAbstractSocket::error 信号，老版本仍需指定类型取信号。
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
const auto kSocketErrorSignal = &QAbstractSocket::errorOccurred;
#else
typedef void (QAbstractSocket::*SocketErrorSignal)(QAbstractSocket::SocketError);
const SocketErrorSignal kSocketErrorSignal = &QAbstractSocket::error;
#endif

}  // namespace

PlaneLink::PlaneLink(BusKind bus, NetPlane plane, PlaneLinkSink* sink)
    : QObject(0)
    , m_bus(bus)
    , m_plane(plane)
    , m_sink(sink)
    , m_open(false)
    , m_outboundUp(false)
    , m_peerPort(0)
    , m_server(0)
    , m_outbound(0)
    , m_udp(0)
    , m_connecting(false)
    , m_stalled(false)
    , m_bindFailed(false)
    , m_heartbeatMs(kDefaultHeartbeatMs)
    , m_nextAcceptOrder(0) {
    m_inboundClock.start();
}

PlaneLink::~PlaneLink() {
    closeSockets();
}

void PlaneLink::setAuthSecret(const QByteArray& secret) {
    m_authSecret = secret;
}

void PlaneLink::setHeartbeatMs(int heartbeatMs) {
    if (heartbeatMs >= kHeartbeatMsMin && heartbeatMs <= kHeartbeatMsMax) {
        m_heartbeatMs = heartbeatMs;
    }
}

bool PlaneLink::open(const PlaneAddress& address) {
    if (m_open) {
        return true;
    }
    QHostAddress local;
    if (!local.setAddress(address.localAddress) || !m_peer.setAddress(address.peerAddress)) {
        return false;
    }
    if (address.localPort <= 0 || address.localPort > kMaxPort || address.peerPort <= 0 ||
        address.peerPort > kMaxPort) {
        return false;
    }
    m_local = local;
    const quint16 localPort = static_cast<quint16>(address.localPort);
    m_peerPort = static_cast<quint16>(address.peerPort);

    if (m_bus == kBusTcp) {
        m_server = new QTcpServer(this);
        // 厂站内部双网总线一律直连对应网卡，不经系统 HTTP/SOCKS 代理（否则 Windows 开启系统代理时
        // bind(local, 0) 会被代理层拒绝，导致多网卡/回环源地址绑定失败）。
        m_server->setProxy(QNetworkProxy::NoProxy);
        connect(m_server, &QTcpServer::newConnection, this, [this]() { onNewConnection(); });
        if (!m_server->listen(local, localPort)) {
            closeSockets();
            return false;
        }
        m_outbound = new QTcpSocket(this);
        m_outbound->setProxy(QNetworkProxy::NoProxy);
        // 心跳和小报文不能被 Nagle 攒着等，同时开启 TCP keepalive 尽早发现半开断链。
        m_outbound->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        m_outbound->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        connect(m_outbound, &QTcpSocket::connected, this, [this]() {
            m_connecting = false;
            m_stalled = false;
            reportOutbound(true);
        });
        connect(m_outbound, &QTcpSocket::disconnected, this, [this]() {
            m_connecting = false;
            m_stalled = false;
            reportOutbound(false);
        });
        connect(m_outbound, kSocketErrorSignal, this, [this](QAbstractSocket::SocketError) {
            m_connecting = false;
            m_stalled = false;
            reportOutbound(false);
        });
    } else {
        m_udp = new QUdpSocket(this);
        m_udp->setProxy(QNetworkProxy::NoProxy);
        connect(m_udp, &QUdpSocket::readyRead, this, [this]() { onDatagrams(); });
        if (!m_udp->bind(local, localPort)) {
            closeSockets();
            return false;
        }
    }

    m_open = true;
    m_connecting = false;
    m_stalled = false;
    if (m_bus == kBusUdp) {
        // UDP 绑定成功即视为出站可用，没有连接过程。
        reportOutbound(true);
    } else {
        retry();
    }
    return true;
}

void PlaneLink::close() {
    if (!m_open) {
        return;
    }
    m_open = false;
    closeSockets();
}

bool PlaneLink::isOpen() const {
    return m_open;
}

bool PlaneLink::outboundUp() const {
    return m_open && m_outboundUp;
}

void PlaneLink::retry() {
    if (!m_open || m_bus != kBusTcp || m_outbound == 0) {
        return;
    }
    evictIdleInbound();
    const QAbstractSocket::SocketState state = m_outbound->state();
    if (state == QAbstractSocket::UnconnectedState) {
        m_stalled = false;
        if (shouldBindLocal(m_local) && !m_outbound->bind(m_local, 0)) {
            // 绑定本端平面地址失败（网卡掉线、地址被摘或被占）：本轮不发起连接并报出站断开，
            // 绝不忽略失败让系统按路由表从另一平面网卡出站，造成双网串网、对端收到错误源地址。
            if (!m_bindFailed) {
                m_bindFailed = true;
                qWarning("arp_netbus: plane %d cannot bind outbound source %s: %s",
                         static_cast<int>(m_plane), qPrintable(m_local.toString()),
                         qPrintable(m_outbound->errorString()));
            }
            m_outbound->abort();
            m_connecting = false;
            reportOutbound(false);
            return;
        }
        m_bindFailed = false;
        m_outbound->connectToHost(m_peer, m_peerPort);
        m_connecting = true;
        m_connectClock.start();
        return;
    }
    if (state == QAbstractSocket::ConnectingState || state == QAbstractSocket::HostLookupState) {
        if (m_connecting && m_connectClock.elapsed() >= kConnectTimeoutMs) {
            m_connecting = false;
            m_outbound->abort();
            reportOutbound(false);
        }
        return;
    }
    if (state == QAbstractSocket::ConnectedState) {
        m_connecting = false;
        if (m_outbound->bytesToWrite() > kMaxPendingBytes) {
            if (!m_stalled) {
                m_stalled = true;
                m_stallClock.start();
            } else if (m_stallClock.elapsed() >= kStallTimeoutMs) {
                m_stalled = false;
                m_outbound->abort();
                reportOutbound(false);
            }
        } else {
            m_stalled = false;
        }
    }
}

bool PlaneLink::send(const QByteArray& bytes, bool highPriority) {
    if (!m_open) {
        return false;
    }
    if (m_bus == kBusUdp) {
        if (m_udp == 0) {
            return false;
        }
        return m_udp->writeDatagram(bytes, m_peer, m_peerPort) == bytes.size();
    }
    if (m_outbound == 0 || m_outbound->state() != QAbstractSocket::ConnectedState) {
        return false;
    }
    const qint64 limit = highPriority ? kMaxPriorityPendingBytes : kMaxPendingBytes;
    if (m_outbound->bytesToWrite() > limit) {
        if (!m_stalled) {
            m_stalled = true;
            m_stallClock.start();
        }
        return false;
    }
    if (m_outbound->bytesToWrite() <= kMaxPendingBytes) {
        m_stalled = false;
    }
    return m_outbound->write(bytes) == bytes.size();
}

void PlaneLink::reportOutbound(bool up) {
    m_outboundUp = up;
    if (m_sink != 0) {
        m_sink->onLinkOutbound(m_bus, m_plane, up);
    }
}

void PlaneLink::closeSockets() {
    // 先断开信号再释放：已关闭的套接字不能再回调到上层。
    const QList<QTcpSocket*> inbound = m_inbound.keys();
    for (int i = 0; i < inbound.size(); ++i) {
        QTcpSocket* socket = inbound.at(i);
        socket->disconnect();
        socket->abort();
        delete socket;
    }
    m_inbound.clear();

    if (m_server != 0) {
        m_server->disconnect();
        m_server->close();
        delete m_server;
        m_server = 0;
    }
    if (m_outbound != 0) {
        m_outbound->disconnect();
        m_outbound->abort();
        delete m_outbound;
        m_outbound = 0;
    }
    if (m_udp != 0) {
        m_udp->disconnect();
        m_udp->close();
        delete m_udp;
        m_udp = 0;
    }
    m_outboundUp = false;
    m_connecting = false;
    m_stalled = false;
}

void PlaneLink::onNewConnection() {
    while (m_server != 0 && m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        if (socket == 0) {
            break;
        }
        // 只接受配置的对端地址，非授权来源直接拒绝，绝不驱逐合法对端既有入站连接。
        if (!samePeerHost(socket->peerAddress(), m_peer)) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        // 合法对端闪断重连占满入站槽位时，按 LRU 驱逐最久无有效帧的半开旧连接，避免永久拒连。
        while (m_inbound.size() >= kMaxInboundConnections) {
            evictOldestInbound();
        }
        socket->setParent(this);
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        // 限制单条入站 TCP 套接字内核/Qt 读缓冲上限，突发流量时自然施加 TCP 流控背压而不是强断连接。
        socket->setReadBufferSize(kInboundReadBufferBytes);
        InboundBuffer entry;
        entry.lastActiveMs = m_inboundClock.elapsed();
        entry.acceptOrder = ++m_nextAcceptOrder;
        m_inbound.insert(socket, entry);
        connect(socket, &QTcpSocket::readyRead, this,
                [this, socket]() { onInboundReady(socket); });
        connect(socket, &QTcpSocket::disconnected, this,
                [this, socket]() { forgetInbound(socket); });
        connect(socket, kSocketErrorSignal, this,
                [this, socket](QAbstractSocket::SocketError) { forgetInbound(socket); });
    }
}

void PlaneLink::onInboundReady(QTcpSocket* socket) {
    QHash<QTcpSocket*, InboundBuffer>::iterator it = m_inbound.find(socket);
    if (it == m_inbound.end()) {
        return;
    }
    // 逐块读入并按读偏移逐帧解码，避免逐帧 remove(0) 产生 O(n^2) 搬移；
    // 仅在单帧非法、认证失败或解完后半帧残留超过单帧上限时才断连。
    while (socket->bytesAvailable() > 0) {
        const QByteArray chunk = socket->read(kInboundReadChunkBytes);
        if (chunk.isEmpty()) {
            break;
        }
        it.value().data.append(chunk);
        for (;;) {
            Frame frame;
            int consumed = 0;
            const FrameStatus status = FrameCodec::decodeFrame(it.value().data, it.value().offset,
                                                               &frame, &consumed, m_authSecret);
            if (status == kFrameNeedMore) {
                break;
            }
            // 格式错误、HMAC 认证失败或平面号与套接字不符，说明这条连接不可信，直接断开。
            if (status == kFrameBad || frame.plane != m_plane) {
                forgetInbound(socket);
                return;
            }
            it.value().offset += consumed;
            it.value().lastActiveMs = m_inboundClock.elapsed();
            if (m_sink != 0) {
                m_sink->onLinkFrame(m_bus, m_plane, frame);
            }
            // 上层回调里可能已经关闭了链路，重新查找，不沿用可能失效的迭代器。
            it = m_inbound.find(socket);
            if (it == m_inbound.end()) {
                return;
            }
        }
        InboundBuffer& buf = it.value();
        const int remaining = buf.data.size() - buf.offset;
        if (remaining <= 0) {
            buf.data.clear();
            buf.offset = 0;
        } else if (buf.offset >= kInboundCompactThreshold || buf.offset * 2 >= buf.data.size()) {
            buf.data.remove(0, buf.offset);
            buf.offset = 0;
        }
        if ((buf.data.size() - buf.offset) > kMaxPartialFrameBytes) {
            forgetInbound(socket);
            return;
        }
    }
}

void PlaneLink::onDatagrams() {
    while (m_udp != 0 && m_udp->hasPendingDatagrams()) {
        const qint64 size = m_udp->pendingDatagramSize();
        if (size < 0 || size > kMaxPartialFrameBytes) {
            QByteArray discard;
            m_udp->readDatagram(discard.data(), 0);
            continue;
        }
        QByteArray datagram(static_cast<int>(size), Qt::Uninitialized);
        QHostAddress sender;
        if (m_udp->readDatagram(datagram.data(), size, &sender) < 0) {
            return;
        }
        if (!samePeerHost(sender, m_peer)) {
            continue;
        }
        Frame frame;
        int consumed = 0;
        if (FrameCodec::decodeFrame(datagram, 0, &frame, &consumed, m_authSecret) != kFrameOk ||
            consumed != datagram.size() || frame.plane != m_plane) {
            continue;
        }
        if (m_sink != 0) {
            m_sink->onLinkFrame(m_bus, m_plane, frame);
        }
    }
}

void PlaneLink::forgetInbound(QTcpSocket* socket) {
    if (!m_inbound.contains(socket)) {
        return;
    }
    m_inbound.remove(socket);
    socket->disconnect();
    socket->abort();
    // 可能正处于该套接字的信号回调中，延后释放。
    socket->deleteLater();
}

void PlaneLink::evictIdleInbound() {
    if (m_inbound.isEmpty()) {
        return;
    }
    const qint64 nowMs = m_inboundClock.elapsed();
    const qint64 scaledMs = static_cast<qint64>(m_heartbeatMs) * kInboundIdleHeartbeatMultiple;
    const qint64 idleLimitMs =
        (scaledMs > kMinInboundIdleTimeoutMs) ? scaledMs : kMinInboundIdleTimeoutMs;
    QList<QTcpSocket*> stale;
    for (QHash<QTcpSocket*, InboundBuffer>::const_iterator it = m_inbound.constBegin();
         it != m_inbound.constEnd(); ++it) {
        if (nowMs - it.value().lastActiveMs >= idleLimitMs) {
            stale.append(it.key());
        }
    }
    for (int i = 0; i < stale.size(); ++i) {
        forgetInbound(stale.at(i));
    }
}

void PlaneLink::evictOldestInbound() {
    QTcpSocket* victim = 0;
    qint64 oldestActiveMs = 0;
    quint64 oldestOrder = 0;
    for (QHash<QTcpSocket*, InboundBuffer>::const_iterator it = m_inbound.constBegin();
         it != m_inbound.constEnd(); ++it) {
        const qint64 activeMs = it.value().lastActiveMs;
        const quint64 order = it.value().acceptOrder;
        if (victim == 0 || activeMs < oldestActiveMs ||
            (activeMs == oldestActiveMs && order < oldestOrder)) {
            victim = it.key();
            oldestActiveMs = activeMs;
            oldestOrder = order;
        }
    }
    if (victim != 0) {
        forgetInbound(victim);
    }
}

}  // namespace netbus
}  // namespace arp
