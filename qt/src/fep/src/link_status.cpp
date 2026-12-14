#include "arp/fep/link_status.h"

#include "arp/fep/hub_control.h"

#include <QtCore/QElapsedTimer>
#include <QtCore/QJsonArray>
#include <QtNetwork/QLocalSocket>

namespace arp {
namespace fep {

QString linkStatusName(const QString& instanceName)
{
    return QStringLiteral("arp3000.%1.fep_link").arg(instanceName);
}

QJsonObject linkStatusToJson(const LinkStatusSnapshot& snapshot)
{
    QJsonObject root;
    root.insert(QStringLiteral("ok"), true);
    root.insert(QStringLiteral("instanceName"), snapshot.instanceName);
    root.insert(QStringLiteral("nodeAliaId"), static_cast<double>(snapshot.nodeAliaId));
    root.insert(QStringLiteral("nodeName"), snapshot.nodeName);
    root.insert(QStringLiteral("bundleId"), snapshot.bundleId);
    root.insert(QStringLiteral("bundleSha256"), snapshot.bundleSha256);
    root.insert(QStringLiteral("dbConfigVersion"), static_cast<double>(snapshot.dbConfigVersion));
    root.insert(QStringLiteral("hasPreviousBundle"), snapshot.hasPreviousBundle);
    root.insert(QStringLiteral("pendingSoeCount"), snapshot.pendingSoeCount);
    root.insert(QStringLiteral("rxTotalFrames"), static_cast<double>(snapshot.rxTotalFrames));
    root.insert(QStringLiteral("txTotalFrames"), static_cast<double>(snapshot.txTotalFrames));
    root.insert(QStringLiteral("dedupTotalDrops"), static_cast<double>(snapshot.dedupTotalDrops));
    root.insert(QStringLiteral("lastDeployUtcMs"), static_cast<double>(snapshot.lastDeployUtcMs));
    root.insert(QStringLiteral("lastDeploySummary"), snapshot.lastDeploySummary);

    QJsonArray hubs;
    for (int i = 0; i < snapshot.hubs.size(); ++i) {
        const LinkHubStatus& h = snapshot.hubs.at(i);
        QJsonObject o;
        o.insert(QStringLiteral("hostA"), h.hostA);
        o.insert(QStringLiteral("portA"), static_cast<int>(h.portA));
        o.insert(QStringLiteral("planeAUp"), h.planeAUp);
        o.insert(QStringLiteral("hostB"), h.hostB);
        o.insert(QStringLiteral("portB"), static_cast<int>(h.portB));
        o.insert(QStringLiteral("planeBUp"), h.planeBUp);
        o.insert(QStringLiteral("serverRole"), h.serverRole);
        o.insert(QStringLiteral("roleEpoch"), static_cast<double>(h.roleEpoch));
        o.insert(QStringLiteral("isActive"), h.isActive);
        o.insert(QStringLiteral("lastRxUtcMs"), static_cast<double>(h.lastRxUtcMs));
        o.insert(QStringLiteral("rxFrames"), static_cast<double>(h.rxFrames));
        o.insert(QStringLiteral("txFrames"), static_cast<double>(h.txFrames));
        o.insert(QStringLiteral("dedupDrops"), static_cast<double>(h.dedupDrops));
        hubs.append(o);
    }
    root.insert(QStringLiteral("hubs"), hubs);
    return root;
}

bool linkStatusFromJson(const QJsonObject& obj, LinkStatusSnapshot* out)
{
    if (out == nullptr || !obj.value(QStringLiteral("ok")).toBool(false)) {
        return false;
    }
    LinkStatusSnapshot s;
    s.instanceName = obj.value(QStringLiteral("instanceName")).toString();
    s.nodeAliaId = static_cast<qint64>(obj.value(QStringLiteral("nodeAliaId")).toDouble(0.0));
    s.nodeName = obj.value(QStringLiteral("nodeName")).toString();
    s.bundleId = obj.value(QStringLiteral("bundleId")).toString();
    s.bundleSha256 = obj.value(QStringLiteral("bundleSha256")).toString();
    s.dbConfigVersion =
        static_cast<qint64>(obj.value(QStringLiteral("dbConfigVersion")).toDouble(0.0));
    s.hasPreviousBundle = obj.value(QStringLiteral("hasPreviousBundle")).toBool(false);
    s.pendingSoeCount = obj.value(QStringLiteral("pendingSoeCount")).toInt(0);
    s.rxTotalFrames = static_cast<quint64>(obj.value(QStringLiteral("rxTotalFrames")).toDouble(0.0));
    s.txTotalFrames = static_cast<quint64>(obj.value(QStringLiteral("txTotalFrames")).toDouble(0.0));
    s.dedupTotalDrops =
        static_cast<quint64>(obj.value(QStringLiteral("dedupTotalDrops")).toDouble(0.0));
    s.lastDeployUtcMs =
        static_cast<qint64>(obj.value(QStringLiteral("lastDeployUtcMs")).toDouble(0.0));
    s.lastDeploySummary = obj.value(QStringLiteral("lastDeploySummary")).toString();

    const QJsonArray arr = obj.value(QStringLiteral("hubs")).toArray();
    for (int i = 0; i < arr.size(); ++i) {
        const QJsonObject o = arr.at(i).toObject();
        LinkHubStatus h;
        h.hostA = o.value(QStringLiteral("hostA")).toString();
        h.portA = static_cast<quint16>(o.value(QStringLiteral("portA")).toInt(0));
        h.planeAUp = o.value(QStringLiteral("planeAUp")).toBool(false);
        h.hostB = o.value(QStringLiteral("hostB")).toString();
        h.portB = static_cast<quint16>(o.value(QStringLiteral("portB")).toInt(0));
        h.planeBUp = o.value(QStringLiteral("planeBUp")).toBool(false);
        h.serverRole = o.value(QStringLiteral("serverRole")).toInt(rtdb::NodeRoleUnknown);
        h.roleEpoch = static_cast<quint32>(o.value(QStringLiteral("roleEpoch")).toDouble(0.0));
        h.isActive = o.value(QStringLiteral("isActive")).toBool(false);
        h.lastRxUtcMs = static_cast<qint64>(o.value(QStringLiteral("lastRxUtcMs")).toDouble(0.0));
        h.rxFrames = static_cast<quint64>(o.value(QStringLiteral("rxFrames")).toDouble(0.0));
        h.txFrames = static_cast<quint64>(o.value(QStringLiteral("txFrames")).toDouble(0.0));
        h.dedupDrops = static_cast<quint64>(o.value(QStringLiteral("dedupDrops")).toDouble(0.0));
        s.hubs.append(h);
    }
    *out = s;
    return true;
}

LinkStatusClient::LinkStatusClient(const QString& socketName) : m_socketName(socketName) {}

QString LinkStatusClient::socketName() const
{
    return m_socketName;
}

bool LinkStatusClient::requestStatus(LinkStatusSnapshot* out, QString* error, int timeoutMs) const
{
    if (out == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("状态输出参数为空");
        }
        return false;
    }
    if (m_socketName.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置桥接状态通道名为空");
        }
        return false;
    }

    QLocalSocket socket;
    QElapsedTimer elapsed;
    elapsed.start();
    const int waitLimit = timeoutMs > 0 ? timeoutMs : 3000;
    socket.connectToServer(m_socketName);
    if (!socket.waitForConnected(waitLimit)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法连接前置桥接状态通道 %1：%2")
                         .arg(m_socketName, socket.errorString());
        }
        return false;
    }

    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("status"));
    const QByteArray packet = encodeLocalPacket(req);
    if (socket.write(packet) != packet.size()) {
        if (error != nullptr) {
            *error = QStringLiteral("写入前置桥接状态请求失败：%1").arg(socket.errorString());
        }
        return false;
    }
    while (socket.bytesToWrite() > 0) {
        const int remain = waitLimit - static_cast<int>(elapsed.elapsed());
        if (remain <= 0 || !socket.waitForBytesWritten(remain)) {
            if (error != nullptr) {
                *error = QStringLiteral("发送前置桥接状态请求超时");
            }
            return false;
        }
    }

    QByteArray rxBuf;
    QVector<QJsonObject> packets;
    while (packets.isEmpty()) {
        const int remain = waitLimit - static_cast<int>(elapsed.elapsed());
        if (remain <= 0) {
            if (error != nullptr) {
                *error = QStringLiteral("读取前置桥接状态超时");
            }
            return false;
        }
        if (socket.bytesAvailable() == 0 && !socket.waitForReadyRead(remain)) {
            if (error != nullptr) {
                *error = QStringLiteral("读取前置桥接状态失败：%1").arg(socket.errorString());
            }
            return false;
        }
        rxBuf.append(socket.readAll());
        QString parseErr;
        if (!extractLocalPackets(&rxBuf, &packets, &parseErr)) {
            if (error != nullptr) {
                *error = parseErr;
            }
            return false;
        }
    }

    socket.disconnectFromServer();
    if (!linkStatusFromJson(packets.first(), out)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置桥接返回的状态格式无效");
        }
        return false;
    }
    return true;
}

LinkStatusWatcher::LinkStatusWatcher(QObject* parent)
    : QObject(parent)
    , m_socketName()
    , m_socket(new QLocalSocket(this))
    , m_rxBuffer()
    , m_timeoutTimer(this)
    , m_inFlight(false)
    , m_delivered(false)
{
    m_timeoutTimer.setSingleShot(true);
    connect(m_socket, &QLocalSocket::connected, this, &LinkStatusWatcher::onConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &LinkStatusWatcher::onReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &LinkStatusWatcher::onDisconnected);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(m_socket, &QLocalSocket::errorOccurred, this,
            [this](QLocalSocket::LocalSocketError) {
                if (m_inFlight && !m_delivered) {
                    const QString reason = m_socket->errorString();
                    finishRequest();
                    emit statusUnavailable(reason);
                }
            });
#else
    connect(m_socket,
            static_cast<void (QLocalSocket::*)(QLocalSocket::LocalSocketError)>(
                &QLocalSocket::error),
            this, [this](QLocalSocket::LocalSocketError) {
                if (m_inFlight && !m_delivered) {
                    const QString reason = m_socket->errorString();
                    finishRequest();
                    emit statusUnavailable(reason);
                }
            });
#endif
    connect(&m_timeoutTimer, &QTimer::timeout, this, &LinkStatusWatcher::onTimeout);
}

LinkStatusWatcher::~LinkStatusWatcher()
{
    m_timeoutTimer.stop();
    m_socket->abort();
}

void LinkStatusWatcher::setSocketName(const QString& socketName)
{
    if (m_socketName == socketName) {
        return;
    }
    m_socketName = socketName;
    if (m_inFlight) {
        finishRequest();
    }
}

QString LinkStatusWatcher::socketName() const
{
    return m_socketName;
}

void LinkStatusWatcher::requestRefresh()
{
    if (m_inFlight || m_socketName.isEmpty()) {
        return;
    }
    m_inFlight = true;
    m_delivered = false;
    m_rxBuffer.clear();
    m_timeoutTimer.start(800);
    m_socket->connectToServer(m_socketName);
}

void LinkStatusWatcher::onConnected()
{
    if (!m_inFlight) {
        return;
    }
    QJsonObject req;
    req.insert(QStringLiteral("op"), QStringLiteral("status"));
    m_socket->write(encodeLocalPacket(req));
    m_socket->flush();
}

void LinkStatusWatcher::onReadyRead()
{
    if (!m_inFlight) {
        return;
    }
    m_rxBuffer.append(m_socket->readAll());
    QVector<QJsonObject> packets;
    QString parseErr;
    if (!extractLocalPackets(&m_rxBuffer, &packets, &parseErr)) {
        finishRequest();
        emit statusUnavailable(parseErr);
        return;
    }
    if (!packets.isEmpty()) {
        LinkStatusSnapshot snap;
        if (linkStatusFromJson(packets.first(), &snap)) {
            m_delivered = true;
            finishRequest();
            emit statusUpdated(snap);
        } else {
            finishRequest();
            emit statusUnavailable(QStringLiteral("前置桥接状态格式无效"));
        }
    }
}

void LinkStatusWatcher::onDisconnected()
{
    if (m_inFlight && !m_delivered) {
        finishRequest();
        emit statusUnavailable(QStringLiteral("桥接状态通道已断开"));
    }
}

void LinkStatusWatcher::onTimeout()
{
    if (m_inFlight && !m_delivered) {
        finishRequest();
        emit statusUnavailable(QStringLiteral("查询前置桥接状态超时"));
    }
}

void LinkStatusWatcher::finishRequest()
{
    m_timeoutTimer.stop();
    m_inFlight = false;
    m_rxBuffer.clear();
    if (m_socket->state() != QLocalSocket::UnconnectedState) {
        m_socket->abort();
    }
}

}  // namespace fep
}  // namespace arp
