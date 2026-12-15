#include "arp/front/tcp_server_transport.h"

#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

namespace arp {
namespace front {

namespace {

// 与 TcpClientTransport 一致的单连接待写缓冲上限（1 MiB），防止对端停读导致服务端发送队列无限膨胀。
const qint64 kMaxPendingWriteBytes = 1024 * 1024;

}  // namespace

TcpServerTransport::TcpServerTransport(QObject* parent)
    : ByteTransport(parent),
      m_server(new QTcpServer(this)),
      m_socket(nullptr),
      m_port(0),
      m_bindAddress(),
      m_allowedPeers(),
      m_idleTimer(),
      m_idleTimeoutMs(0)
{
    // 厂站监听端口直接绑定本机网卡，不受系统代理配置干扰。
    m_server->setProxy(QNetworkProxy::NoProxy);
    m_idleTimer.setSingleShot(true);
    connect(m_server, SIGNAL(newConnection()), this, SLOT(onNewConnection()));
    connect(&m_idleTimer, SIGNAL(timeout()), this, SLOT(onIdleTimeout()));
}

TcpServerTransport::~TcpServerTransport()
{
    dropSocket();
}

void TcpServerTransport::setListenPort(int port)
{
    m_port = port;
}

void TcpServerTransport::setBindAddress(const QString& address)
{
    m_bindAddress = address.trimmed();
}

void TcpServerTransport::setAllowedPeers(const QStringList& addresses)
{
    m_allowedPeers.clear();
    for (int i = 0; i < addresses.size(); ++i) {
        const QString item = addresses.at(i).trimmed();
        if (!item.isEmpty()) {
            m_allowedPeers.append(item);
        }
    }
}

void TcpServerTransport::setIdleTimeoutMs(int ms)
{
    m_idleTimeoutMs = ms > 0 ? ms : 0;
    if (m_idleTimeoutMs <= 0) {
        m_idleTimer.stop();
    } else if (m_socket != nullptr) {
        m_idleTimer.start(m_idleTimeoutMs);
    }
}

int TcpServerTransport::idleTimeoutMs() const
{
    return m_idleTimeoutMs;
}

quint16 TcpServerTransport::listenPort() const
{
    return m_server->isListening() ? m_server->serverPort() : 0;
}

void TcpServerTransport::open()
{
    if (m_server->isListening()) {
        return;
    }
    if (m_port < 0 || m_port > 65535) {
        setErrorText(tr("监听端口无效"));
        emit errorOccurred(errorText());
        return;
    }
    QHostAddress bindAddress(QHostAddress::Any);
    if (!m_bindAddress.isEmpty() && !bindAddress.setAddress(m_bindAddress)) {
        setErrorText(tr("监听地址无效"));
        emit errorOccurred(errorText());
        return;
    }
    if (!m_server->listen(bindAddress, static_cast<quint16>(m_port))) {
        setErrorText(m_server->errorString());
        emit errorOccurred(errorText());
        return;
    }
    m_port = m_server->serverPort();
}

void TcpServerTransport::close()
{
    m_server->close();
    if (m_socket != nullptr) {
        dropSocket();
        emit disconnected();
    }
}

bool TcpServerTransport::isOpen() const
{
    return m_socket != nullptr;
}

qint64 TcpServerTransport::write(const QByteArray& bytes)
{
    if (m_socket == nullptr) {
        setErrorText(tr("没有连接，无法发送"));
        return -1;
    }
    if (m_socket->bytesToWrite() > kMaxPendingWriteBytes) {
        setErrorText(tr("发送缓冲积压过多，断开连接"));
        dropSocket();
        emit disconnected();
        return -1;
    }
    return m_socket->write(bytes);
}

bool TcpServerTransport::peerAllowed(const QTcpSocket* socket) const
{
    if (m_allowedPeers.isEmpty()) {
        return true;
    }
    const QHostAddress peer = socket->peerAddress();
    for (int i = 0; i < m_allowedPeers.size(); ++i) {
        QHostAddress allowed;
        if (allowed.setAddress(m_allowedPeers.at(i))
            && peer.isEqual(allowed, QHostAddress::ConvertV4MappedToIPv4)) {
            return true;
        }
    }
    return false;
}

void TcpServerTransport::onNewConnection()
{
    while (m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        if (!peerAllowed(socket)) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        socket->setReadBufferSize(512 * 1024);
        const bool replacing = m_socket != nullptr;
        dropSocket();
        if (replacing) {
            // 替换旧连接时通知上层断开，避免把旧连接的半帧残留与新连接字节流拼接。
            emit disconnected();
        }
        m_socket = socket;
        connect(m_socket, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
        connect(m_socket, SIGNAL(disconnected()), this, SLOT(onDisconnected()));
        armIdleTimer();
        emit opened();
    }
}

void TcpServerTransport::onReadyRead()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    if (socket == nullptr || socket != m_socket) {
        return;
    }
    const QByteArray bytes = socket->readAll();
    if (!bytes.isEmpty()) {
        armIdleTimer();
        emit bytesReceived(bytes);
    }
}

void TcpServerTransport::onDisconnected()
{
    if (sender() != m_socket) {
        return;
    }
    dropSocket();
    emit disconnected();
}

void TcpServerTransport::onIdleTimeout()
{
    if (m_socket == nullptr) {
        return;
    }
    setErrorText(tr("入站连接长时间无报文，断开半开连接"));
    emit errorOccurred(errorText());
    dropSocket();
    emit disconnected();
}

void TcpServerTransport::armIdleTimer()
{
    if (m_idleTimeoutMs > 0 && m_socket != nullptr) {
        m_idleTimer.start(m_idleTimeoutMs);
    }
}

void TcpServerTransport::dropSocket()
{
    m_idleTimer.stop();
    if (m_socket == nullptr) {
        return;
    }
    QTcpSocket* socket = m_socket;
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
}

}  // namespace front
}  // namespace arp
