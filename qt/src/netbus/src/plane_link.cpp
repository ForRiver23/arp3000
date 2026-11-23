#include "plane_link.h"

#include <QAbstractSocket>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>

namespace arp {
namespace netbus {

namespace {

// 出站积压超过这个值就不再写，避免对端不读时内存无限增长。
const qint64 kMaxPendingBytes = 1024 * 1024;
const int kMaxPort = 65535;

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
    , m_udp(0) {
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
    const quint16 localPort = static_cast<quint16>(address.localPort);
    m_peerPort = static_cast<quint16>(address.peerPort);

    if (m_bus == kBusTcp) {
        m_server = new QTcpServer(this);
        connect(m_server, &QTcpServer::newConnection, this, [this]() { onNewConnection(); });
        if (!m_server->listen(local, localPort)) {
            closeSockets();
            return false;
        }
        m_outbound = new QTcpSocket(this);
        // 心跳和小报文不能被 Nagle 攒着等，否则保活周期会被放大。
        m_outbound->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        connect(m_outbound, &QTcpSocket::connected, this, [this]() { reportOutbound(true); });
        connect(m_outbound, &QTcpSocket::disconnected, this, [this]() { reportOutbound(false); });
        connect(m_outbound, kSocketErrorSignal, this,
                [this](QAbstractSocket::SocketError) { reportOutbound(false); });
    } else {
        m_udp = new QUdpSocket(this);
        connect(m_udp, &QUdpSocket::readyRead, this, [this]() { onDatagrams(); });
        if (!m_udp->bind(local, localPort)) {
            closeSockets();
            return false;
        }
    }

    m_open = true;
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
    if (m_outbound->state() == QAbstractSocket::UnconnectedState) {
        m_outbound->connectToHost(m_peer, m_peerPort);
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
        return false;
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
}

void PlaneLink::onNewConnection() {
    while (m_server != 0 && m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        if (socket == 0) {
            break;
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
    it.value().append(socket->readAll());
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
        if (size < 0) {
            return;
        }
        QByteArray datagram(static_cast<int>(size), Qt::Uninitialized);
        if (m_udp->readDatagram(datagram.data(), size) < 0) {
            return;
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
