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

// 出站积压超过这个值就不再写，避免对端不读时内存无限增长。
const qint64 kMaxPendingBytes = 1024 * 1024;
const int kMaxPort = 65535;
// 入站连接与单连接读缓冲上限，避免异常连接耗尽描述符或内存。
const int kMaxInboundConnections = 8;
const int kMaxInboundBufferBytes = 256 * 1024;
// TCP 建连超时与出站拥塞超时：半开死连主动断开重建。
const qint64 kConnectTimeoutMs = 3000;
const qint64 kStallTimeoutMs = 2000;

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
    , m_stalled(false) {
}

PlaneLink::~PlaneLink() {
    closeSockets();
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
    const QAbstractSocket::SocketState state = m_outbound->state();
    if (state == QAbstractSocket::UnconnectedState) {
        m_stalled = false;
        if (shouldBindLocal(m_local)) {
            // 绑定本端平面地址，保证双网各自走对应网卡，且对端收到的源地址与配置一致。
            m_outbound->bind(m_local, 0);
        }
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

bool PlaneLink::send(const QByteArray& bytes) {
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
    if (m_outbound->bytesToWrite() > kMaxPendingBytes) {
        if (!m_stalled) {
            m_stalled = true;
            m_stallClock.start();
        }
        return false;
    }
    m_stalled = false;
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
        // 只接受配置的对端地址，并限制入站并发连接数，防止伪造报文或耗尽句柄。
        if (!samePeerHost(socket->peerAddress(), m_peer) ||
            m_inbound.size() >= kMaxInboundConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setParent(this);
        m_inbound.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this,
                [this, socket]() { onInboundReady(socket); });
        connect(socket, &QTcpSocket::disconnected, this,
                [this, socket]() { forgetInbound(socket); });
        connect(socket, kSocketErrorSignal, this,
                [this, socket](QAbstractSocket::SocketError) { forgetInbound(socket); });
    }
}

void PlaneLink::onInboundReady(QTcpSocket* socket) {
    QHash<QTcpSocket*, QByteArray>::iterator it = m_inbound.find(socket);
    if (it == m_inbound.end()) {
        return;
    }
    if (it.value().size() + socket->bytesAvailable() > kMaxInboundBufferBytes) {
        forgetInbound(socket);
        return;
    }
    it.value().append(socket->readAll());
    if (it.value().size() > kMaxInboundBufferBytes) {
        forgetInbound(socket);
        return;
    }
    for (;;) {
        Frame frame;
        int consumed = 0;
        const FrameStatus status = FrameCodec::decodeFrame(it.value(), &frame, &consumed);
        if (status == kFrameNeedMore) {
            return;
        }
        // 格式错误或平面号与套接字不符，说明这条连接不是本协议的对端，直接断开。
        if (status == kFrameBad || frame.plane != m_plane) {
            forgetInbound(socket);
            return;
        }
        it.value().remove(0, consumed);
        if (m_sink != 0) {
            m_sink->onLinkFrame(m_bus, m_plane, frame);
        }
        // 上层回调里可能已经关闭了链路，重新查找，不沿用可能失效的迭代器。
        it = m_inbound.find(socket);
        if (it == m_inbound.end()) {
            return;
        }
    }
}

void PlaneLink::onDatagrams() {
    while (m_udp != 0 && m_udp->hasPendingDatagrams()) {
        const qint64 size = m_udp->pendingDatagramSize();
        if (size < 0 || size > kMaxInboundBufferBytes) {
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
        if (FrameCodec::decodeFrame(datagram, &frame, &consumed) != kFrameOk ||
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

}  // namespace netbus
}  // namespace arp
