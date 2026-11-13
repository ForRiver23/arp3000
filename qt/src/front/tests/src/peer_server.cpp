#include "arp/front/testing/peer_server.h"

#include <QtCore/QDateTime>
#include <QtCore/QVector>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include "arp/front/testing/check_config.h"
#include "sim_peer.h"

namespace arp {
namespace front {

namespace {

// Modbus TCP 的 MBAP 头长 6 字节，其中第 4、5 字节是后续长度（大端）。
const int kMbapHeaderSize = 6;

}  // namespace

PeerServer::PeerServer(Kind kind, QObject* parent)
    : QObject(parent),
      m_kind(kind),
      m_server(new QTcpServer(this)),
      m_socket(nullptr),
      m_iec104(nullptr),
      m_modbusTcp(nullptr),
      m_rx(),
      m_bytesReceived(0),
      m_silent(false),
      m_held(),
      m_framesSent(0)
{
    connect(m_server, SIGNAL(newConnection()), this, SLOT(onNewConnection()));
}

PeerServer::~PeerServer()
{
    deletePeer();
}

bool PeerServer::listen()
{
    return m_server->listen(QHostAddress(QHostAddress::LocalHost), 0);
}

quint16 PeerServer::port() const
{
    return m_server->serverPort();
}

void PeerServer::onNewConnection()
{
    QTcpSocket* next = m_server->nextPendingConnection();
    if (m_socket != nullptr) {
        next->abort();
        next->deleteLater();
        return;
    }
    m_socket = next;
    m_socket->setParent(this);
    connect(m_socket, SIGNAL(readyRead()), this, SLOT(onReadyRead()));
    connect(m_socket, SIGNAL(disconnected()), this, SLOT(onDisconnected()));
    if (m_kind == Kind::Iec104) {
        const protocol::CommPortLink port =
            checkPortFor(m_server->serverPort(), kCheckIec104ProtocolId);
        m_iec104 = new protocol::test::Iec104SimPeer(iec104CheckName(), port,
                                                     static_cast<quint16>(kCheckCommonAddress));
    } else {
        m_modbusTcp = new protocol::test::ModbusSimPeer(static_cast<quint8>(kCheckModbusSlave));
    }
}

void PeerServer::onReadyRead()
{
    if (m_socket == nullptr) {
        return;
    }
    const QByteArray bytes = m_socket->readAll();
    m_bytesReceived += bytes.size();
    if (m_kind == Kind::Iec104) {
        answerIec104(bytes);
    } else {
        answerModbusTcp(bytes);
    }
}

void PeerServer::onDisconnected()
{
    m_socket->deleteLater();
    m_socket = nullptr;
    m_rx.clear();
    deletePeer();
}

void PeerServer::answerIec104(const QByteArray& bytes)
{
    // 仿真对端内部自己缓存不完整的帧，这里直接整段交给它。
    QVector<QByteArray> replies;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const protocol::SessionError error =
        m_iec104->reply(bytes, protocol::NetSideNone, now, &replies);
    if (error != protocol::SessionOk && error != protocol::SessionNeedMore) {
        writeStderrLine(QStringLiteral("peer: iec104 reply error %1").arg(static_cast<int>(error)));
    }
    for (int i = 0; i < replies.size(); ++i) {
        writeFrame(replies.at(i));
    }
}

void PeerServer::answerModbusTcp(const QByteArray& bytes)
{
    // Modbus TCP 按 MBAP 长度字段切帧，一帧一帧交给仿真对端。
    m_rx.append(bytes);
    while (m_rx.size() >= kMbapHeaderSize) {
        const int length = (static_cast<int>(static_cast<quint8>(m_rx.at(4))) << 8) |
                           static_cast<int>(static_cast<quint8>(m_rx.at(5)));
        if (length < 2) {
            m_rx.clear();
            return;
        }
        const int total = kMbapHeaderSize + length;
        if (m_rx.size() < total) {
            return;
        }
        const QByteArray frame = m_rx.left(total);
        m_rx.remove(0, total);
        QByteArray reply;
        const protocol::SessionError error = m_modbusTcp->replyTcp(frame, &reply);
        if (error != protocol::SessionOk || reply.isEmpty()) {
            writeStderrLine(QStringLiteral("peer: modbus tcp request not answered, error %1")
                                .arg(static_cast<int>(error)));
            continue;
        }
        writeFrame(reply);
    }
}

void PeerServer::closeServer()
{
    m_server->close();
    if (m_socket != nullptr) {
        m_socket->abort();
    }
}

bool PeerServer::sendSinglePointTime(quint32 pointId, bool on, const QDateTime& time)
{
    if (m_iec104 == nullptr || m_socket == nullptr) {
        return false;
    }
    QVector<QByteArray> frames;
    const protocol::SessionError error = m_iec104->emitSinglePointTime(
        pointId, on, time, QDateTime::currentMSecsSinceEpoch(), &frames);
    if (error != protocol::SessionOk) {
        writeStderrLine(
            QStringLiteral("peer: spontaneous single point error %1").arg(static_cast<int>(error)));
        return false;
    }
    for (int i = 0; i < frames.size(); ++i) {
        writeFrame(frames.at(i));
    }
    return true;
}

void PeerServer::setSilent(bool silent)
{
    m_silent = silent;
    if (silent) {
        return;
    }
    const QVector<QByteArray> held = m_held;
    m_held.clear();
    for (int i = 0; i < held.size(); ++i) {
        writeFrame(held.at(i));
    }
}

qint64 PeerServer::bytesReceived() const
{
    return m_bytesReceived;
}

int PeerServer::framesSent() const
{
    return m_framesSent;
}

void PeerServer::writeFrame(const QByteArray& frame)
{
    if (m_silent) {
        m_held.append(frame);
        return;
    }
    if (m_socket != nullptr && m_socket->write(frame) >= 0) {
        ++m_framesSent;
    }
}

void PeerServer::deletePeer()
{
    delete m_iec104;
    m_iec104 = nullptr;
    delete m_modbusTcp;
    m_modbusTcp = nullptr;
}

}  // namespace front
}  // namespace arp
