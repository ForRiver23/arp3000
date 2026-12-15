#include "arp/front/tcp_client_transport.h"

#include "arp/protocol/port_link.h"

#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

namespace arp {
namespace front {

namespace {

// 发送缓冲上限（1 MiB）：对端长时间不读时断开重连，防止积压耗尽内存。
const qint64 kMaxPendingWriteBytes = 1024 * 1024;

}  // namespace

TcpClientTransport::TcpClientTransport(QObject* parent)
    : ByteTransport(parent),
      m_socket(new QTcpSocket(this)),
      m_reconnectTimer(),
      m_connectTimer(),
      m_address(),
      m_port(0),
      m_reconnectMs(kDefaultReconnectMs),
      m_connectTimeoutMs(kDefaultConnectTimeoutMs),
      m_wanted(false),
      m_opened(false)
{
    // 厂站工业规约直连现场装置，不走操作系统 HTTP/SOCKS 代理。
    m_socket->setProxy(QNetworkProxy::NoProxy);
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, SIGNAL(timeout()), this, SLOT(onReconnectTimer()));
    m_connectTimer.setSingleShot(true);
    connect(&m_connectTimer, SIGNAL(timeout()), this, SLOT(onConnectTimeout()));
    connect(m_socket, SIGNAL(connected()), this, SLOT(onConnected()));
    connect(m_socket, SIGNAL(disconnected()), this, SLOT(onDisconnected()));
    connect(m_socket, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
    connect(m_socket, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onSocketError()));
}

TcpClientTransport::~TcpClientTransport()
{
    m_wanted = false;
    m_reconnectTimer.stop();
    m_connectTimer.stop();
}

void TcpClientTransport::setEndpoint(const QString& address, int port)
{
    m_address = address;
    m_port = port;
}

void TcpClientTransport::setEndpointFromNetLink(const protocol::NetLink& link)
{
    setEndpoint(link.activeAddress(), link.PARANETPORT);
}

QString TcpClientTransport::address() const
{
    return m_address;
}

int TcpClientTransport::port() const
{
    return m_port;
}

void TcpClientTransport::setReconnectIntervalMs(int ms)
{
    m_reconnectMs = ms;
    if (m_reconnectMs <= 0) {
        m_reconnectTimer.stop();
    }
}

int TcpClientTransport::reconnectIntervalMs() const
{
    return m_reconnectMs;
}

void TcpClientTransport::setConnectTimeoutMs(int ms)
{
    m_connectTimeoutMs = ms;
}

int TcpClientTransport::connectTimeoutMs() const
{
    return m_connectTimeoutMs;
}

void TcpClientTransport::open()
{
    m_wanted = true;
    if (m_opened || m_socket->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    connectNow();
}

void TcpClientTransport::close()
{
    m_wanted = false;
    m_reconnectTimer.stop();
    m_connectTimer.stop();
    if (m_socket->state() != QAbstractSocket::UnconnectedState) {
        m_socket->abort();
    }
    if (m_opened) {
        m_opened = false;
        emit disconnected();
    }
}

bool TcpClientTransport::isOpen() const
{
    return m_opened;
}

qint64 TcpClientTransport::write(const QByteArray& bytes)
{
    if (!m_opened) {
        setErrorText(tr("连接未建立，无法发送"));
        return -1;
    }
    if (m_socket->bytesToWrite() > kMaxPendingWriteBytes) {
        setErrorText(tr("发送缓冲积压过多，断开重连"));
        m_socket->abort();
        return -1;
    }
    const qint64 written = m_socket->write(bytes);
    if (written < 0) {
        setErrorText(m_socket->errorString());
    }
    return written;
}

void TcpClientTransport::connectNow()
{
    if (m_address.isEmpty() || m_port <= 0 || m_port > 65535) {
        setErrorText(tr("网口地址或端口无效"));
        return;
    }
    m_socket->connectToHost(m_address, static_cast<quint16>(m_port));
    if (m_connectTimeoutMs > 0) {
        m_connectTimer.start(m_connectTimeoutMs);
    }
}

void TcpClientTransport::scheduleReconnect()
{
    if (!m_wanted || m_reconnectMs <= 0) {
        return;
    }
    m_reconnectTimer.start(m_reconnectMs);
}

void TcpClientTransport::onConnected()
{
    m_connectTimer.stop();
    m_socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    m_socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    m_socket->setReadBufferSize(512 * 1024);
    m_opened = true;
    emit opened();
}

void TcpClientTransport::onDisconnected()
{
    const bool wasOpen = m_opened;
    m_opened = false;
    if (wasOpen) {
        emit disconnected();
    }
    scheduleReconnect();
}

void TcpClientTransport::onReadyRead()
{
    const QByteArray bytes = m_socket->readAll();
    if (!bytes.isEmpty()) {
        emit bytesReceived(bytes);
    }
}

void TcpClientTransport::onSocketError()
{
    m_connectTimer.stop();
    setErrorText(m_socket->errorString());
    if (m_socket->state() == QAbstractSocket::UnconnectedState) {
        scheduleReconnect();
    }
}

void TcpClientTransport::onConnectTimeout()
{
    if (m_opened || m_socket->state() == QAbstractSocket::ConnectedState) {
        return;
    }
    setErrorText(tr("连接超时"));
    emit errorOccurred(errorText());
    m_socket->abort();
    scheduleReconnect();
}

void TcpClientTransport::onReconnectTimer()
{
    if (!m_wanted || m_opened || m_socket->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    connectNow();
}

}  // namespace front
}  // namespace arp
