#include "arp/fep/link_service.h"

#include "arp/fep/hub_control.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QRandomGenerator>
#include <QtNetwork/QNetworkProxy>

#include <algorithm>
#include <atomic>

namespace arp {
namespace fep {

namespace {

const std::size_t kMaxDedupWindow = 4096;
const std::size_t kReconcileChunk = 512;
const qint64 kMaxOutboundBytes = 16LL * 1024LL * 1024LL;
const std::size_t kMaxPendingSoes = 65536;
const std::size_t kMaxPendingControlItems = 4096;

quint64 generateSessionNonce()
{
    static std::atomic<quint64> s_seq(0);
    const quint64 seq = ++s_seq;
    quint64 nonce = (static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) << 20) ^
                    QRandomGenerator::global()->generate64() ^ (seq * 0x9E3779B97F4A7C15ULL);
    if (nonce == 0) {
        nonce = seq != 0 ? seq : 1u;
    }
    return nonce;
}

}  // namespace

LinkService::LinkService(QObject* parent)
    : QObject(parent)
    , m_config()
    , m_rtdb(nullptr)
    , m_ownsRtdbAttach(false)
    , m_running(false)
    , m_store()
    , m_bundle()
    , m_ownedAnalogIds()
    , m_ownedDigitalIds()
    , m_ownedPowerIds()
    , m_ownedTargets()
    , m_hubs()
    , m_autoTracked()
    , m_statusServer(this)
    , m_statusConns()
    , m_lastDeployUtcMs(0)
    , m_lastDeploySummary()
    , m_bootNonce(0)
    , m_nextTxSeq(1)
    , m_lastLocalRoleEpoch(0)
    , m_lastOverflowGen(0)
    , m_forceReconcile(false)
    , m_lastActiveHub(nullptr)
    , m_pendingSoes()
    , m_pendingCommandsUp()
    , m_pendingResultsUp()
    , m_scanTimer(this)
    , m_reconcileTimer(this)
    , m_heartbeatTimer(this)
    , m_reconnectTimer(this)
{
    connect(&m_scanTimer, &QTimer::timeout, this, &LinkService::onScanTick);
    connect(&m_reconcileTimer, &QTimer::timeout, this, &LinkService::onReconcileTick);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &LinkService::onHeartbeatTick);
    connect(&m_reconnectTimer, &QTimer::timeout, this, &LinkService::onReconnectTick);
    connect(&m_statusServer, &QLocalServer::newConnection, this,
            &LinkService::onNewStatusConnection);
}

LinkService::~LinkService()
{
    stop();
}

bool LinkService::start(const LinkConfig& config, QString* error, rtdb::RtdbMng* externalRtdb)
{
    if (m_running) {
        stop();
    }
    m_config = config;
    if (m_config.authSecret.isEmpty()) {
        m_config.authSecret = envAuthSecret();
    }
    if (m_config.statusSocketName.isEmpty() && !m_config.instanceName.isEmpty()) {
        m_config.statusSocketName = linkStatusName(m_config.instanceName);
    }

    QString storeDir = m_config.bundleDir;
    if (storeDir.isEmpty() && !m_config.initialBundlePath.isEmpty()) {
        storeDir = QFileInfo(m_config.initialBundlePath).absolutePath();
    }
    if (storeDir.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("必须指定前置配置包目录（--bundle-dir）或配置包文件（--fep-bundle）");
        }
        return false;
    }

    m_store.reset(new front::FepBundleStore(storeDir));
    if (!m_store->hasActive()) {
        if (m_config.initialBundlePath.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包目录 %1 中尚无 active.arpfep，且未指定初始包路径")
                             .arg(storeDir);
            }
            m_store.reset();
            return false;
        }
        QFile initFile(m_config.initialBundlePath);
        if (!initFile.open(QIODevice::ReadOnly)) {
            if (error != nullptr) {
                *error = QStringLiteral("打开初始前置配置包失败 %1：%2")
                             .arg(m_config.initialBundlePath, initFile.errorString());
            }
            m_store.reset();
            return false;
        }
        const QByteArray raw = initFile.readAll();
        initFile.close();
        if (!m_store->applyBytes(raw, &m_bundle, error)) {
            m_store.reset();
            return false;
        }
    } else {
        if (!m_store->loadActive(&m_bundle, error)) {
            m_store.reset();
            return false;
        }
    }
    if (m_bundle.meta.nodeAliaId <= 0) {
        // 本机前置节点标识未配（整站包或旧包 NODEALIAID 为 0）：拒绝启动。绝不静默改写成 1，
        // 否则与真实的 1 号前置节点撞号，汇聚侧会把两台前置当成同一台、互相顶掉连接与测点归属。
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包未配置本机前置节点标识 NODEALIAID（当前 %1，必须大于 0），"
                                    "请按本机节点导出配置包")
                         .arg(m_bundle.meta.nodeAliaId);
        }
        m_store.reset();
        m_bundle = front::FepBundle();
        return false;
    }

    m_rtdb = externalRtdb != nullptr ? externalRtdb : &rtdb::RtdbMng::instance();
    m_ownsRtdbAttach = false;
    if (m_config.attachRtdb) {
        if (m_config.instanceName.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("本机实时库实例名不能为空");
            }
            m_store.reset();
            return false;
        }
        const rtdb::WriteStatus st = m_rtdb->attachShared(m_config.instanceName.toStdString());
        if (st != rtdb::kOk && st != rtdb::kAlreadyOpen) {
            if (error != nullptr) {
                *error = QStringLiteral("附着前置本机实时库 %1 失败（状态 %2）")
                             .arg(m_config.instanceName)
                             .arg(static_cast<int>(st));
            }
            m_store.reset();
            return false;
        }
        m_ownsRtdbAttach = (st == rtdb::kOk);
    } else if (!m_rtdb->isOpen()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置本机实时库未打开");
        }
        m_store.reset();
        return false;
    }

    m_bootNonce = generateSessionNonce();
    m_nextTxSeq = (static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) << 20) | 1u;
    m_lastLocalRoleEpoch = static_cast<quint32>(m_rtdb->roleEpoch());
    m_lastDeployUtcMs = 0;
    m_lastDeploySummary.clear();
    m_forceReconcile = true;
    m_lastActiveHub = nullptr;
    m_pendingSoes.clear();
    m_pendingCommandsUp.clear();
    m_pendingResultsUp.clear();
    rebuildOwnedSets();
    initHubPeers();

    if (!m_config.statusSocketName.isEmpty()) {
        QLocalServer::removeServer(m_config.statusSocketName);
        if (!m_statusServer.listen(m_config.statusSocketName)) {
            if (error != nullptr) {
                *error = QStringLiteral("监听本机前置状态通道 %1 失败：%2")
                             .arg(m_config.statusSocketName, m_statusServer.errorString());
            }
            stop();
            return false;
        }
    }

    m_running = true;
    onReconnectTick();
    m_scanTimer.start(m_config.scanIntervalMs > 0 ? m_config.scanIntervalMs : kDefaultScanMs);
    m_reconcileTimer.start(m_config.reconcileIntervalMs > 0 ? m_config.reconcileIntervalMs
                                                            : kDefaultReconcileMs);
    m_heartbeatTimer.start(m_config.heartbeatIntervalMs > 0 ? m_config.heartbeatIntervalMs
                                                            : kDefaultHeartbeatMs);
    m_reconnectTimer.start(m_config.reconnectIntervalMs > 0 ? m_config.reconnectIntervalMs : 500);
    return true;
}

void LinkService::stop()
{
    m_scanTimer.stop();
    m_reconcileTimer.stop();
    m_heartbeatTimer.stop();
    m_reconnectTimer.stop();
    m_running = false;

    const QList<QLocalSocket*> stSockets = m_statusConns.keys();
    for (int i = 0; i < stSockets.size(); ++i) {
        QLocalSocket* s = stSockets.at(i);
        StatusConn* c = m_statusConns.take(s);
        delete c;
        if (s != nullptr) {
            s->disconnect(this);
            s->abort();
            s->deleteLater();
        }
    }
    if (m_statusServer.isListening()) {
        m_statusServer.close();
    }

    for (int i = 0; i < m_hubs.size(); ++i) {
        HubPeer* hub = m_hubs.at(i);
        if (hub->planeA.socket != nullptr) {
            hub->planeA.socket->disconnect(this);
            hub->planeA.socket->abort();
            hub->planeA.socket->deleteLater();
            hub->planeA.socket = nullptr;
        }
        if (hub->planeB.socket != nullptr) {
            hub->planeB.socket->disconnect(this);
            hub->planeB.socket->abort();
            hub->planeB.socket->deleteLater();
            hub->planeB.socket = nullptr;
        }
        delete hub;
    }
    m_hubs.clear();
    m_lastActiveHub = nullptr;
    m_pendingSoes.clear();
    m_pendingCommandsUp.clear();
    m_pendingResultsUp.clear();
    m_autoTracked.clear();
    m_store.reset();
    if (m_ownsRtdbAttach && m_rtdb != nullptr) {
        m_rtdb->close();
    }
    m_ownsRtdbAttach = false;
    m_rtdb = nullptr;
}

bool LinkService::isRunning() const
{
    return m_running;
}

const front::FepBundle& LinkService::activeBundle() const
{
    return m_bundle;
}

QString LinkService::activeBundlePath() const
{
    return m_store ? m_store->activePath() : QString();
}

QString LinkService::statusSocketName() const
{
    return m_statusServer.isListening() ? m_config.statusSocketName : QString();
}

LinkStatusSnapshot LinkService::statusSnapshot() const
{
    LinkStatusSnapshot snap;
    snap.instanceName = m_config.instanceName;
    snap.nodeAliaId = m_bundle.meta.nodeAliaId;
    snap.nodeName = m_bundle.meta.nodeName;
    snap.bundleId = m_bundle.meta.bundleId;
    snap.bundleSha256 = m_bundle.meta.sha256;
    snap.dbConfigVersion = m_bundle.meta.dbConfigVersion;
    snap.hasPreviousBundle = m_store ? m_store->hasPrevious() : false;
    snap.pendingSoeCount =
        (m_rtdb != nullptr && m_rtdb->isOpen()) ? m_rtdb->soeCount() : 0;
    snap.lastDeployUtcMs = m_lastDeployUtcMs;
    snap.lastDeploySummary = m_lastDeploySummary;

    const HubPeer* active = const_cast<LinkService*>(this)->pickActiveHub();
    for (int i = 0; i < m_hubs.size(); ++i) {
        const HubPeer* hub = m_hubs.at(i);
        LinkHubStatus hs;
        hs.hostA = hub->endpoint.hostA;
        hs.portA = hub->endpoint.portA;
        hs.planeAUp = (hub->planeA.socket != nullptr &&
                       hub->planeA.socket->state() == QAbstractSocket::ConnectedState &&
                       hub->planeA.helloAcked);
        hs.hostB = hub->endpoint.hostB;
        hs.portB = hub->endpoint.portB;
        hs.planeBUp = (hub->planeB.socket != nullptr &&
                       hub->planeB.socket->state() == QAbstractSocket::ConnectedState &&
                       hub->planeB.helloAcked);
        hs.serverRole = hub->serverRole;
        hs.roleEpoch = hub->roleEpoch;
        hs.isActive = (hub == active);
        hs.lastRxUtcMs = hub->lastRxUtcMs;
        hs.rxFrames = hub->rxFrames;
        hs.txFrames = hub->txFrames;
        hs.dedupDrops = hub->dedupDrops;
        snap.rxTotalFrames += hs.rxFrames;
        snap.txTotalFrames += hs.txFrames;
        snap.dedupTotalDrops += hs.dedupDrops;
        snap.hubs.append(hs);
    }
    return snap;
}

int LinkService::connectedPlaneCount() const
{
    int count = 0;
    for (int i = 0; i < m_hubs.size(); ++i) {
        const HubPeer* hub = m_hubs.at(i);
        if (hub->planeA.socket != nullptr &&
            hub->planeA.socket->state() == QAbstractSocket::ConnectedState &&
            hub->planeA.helloAcked) {
            ++count;
        }
        if (hub->planeB.socket != nullptr &&
            hub->planeB.socket->state() == QAbstractSocket::ConnectedState &&
            hub->planeB.helloAcked) {
            ++count;
        }
    }
    return count;
}

bool LinkService::hasActiveHub() const
{
    return const_cast<LinkService*>(this)->pickActiveHub() != nullptr;
}

void LinkService::triggerReconcile()
{
    m_forceReconcile = true;
}

void LinkService::rebuildOwnedSets()
{
    m_ownedAnalogIds = m_bundle.ownedAnalogIds();
    m_ownedDigitalIds = m_bundle.ownedDigitalIds();
    m_ownedPowerIds = m_bundle.ownedPowerIds();
    m_ownedTargets = m_bundle.ownedControlTargets();
}

void LinkService::initHubPeers()
{
    QVector<HubEndpoint> endpoints = m_config.hubs;
    if (endpoints.isEmpty()) {
        // 若未在命令行显式给出中心服务器地址，则从配置包携带的 RTNODEINFO 节点表自动推导。
        for (int i = 0; i < m_bundle.nodes.size(); ++i) {
            const front::FepNodeEndpoint& n = m_bundle.nodes.at(i);
            if (n.nodeAliaId == m_bundle.meta.nodeAliaId) {
                continue;
            }
            if (n.addressA.isEmpty() && n.addressB.isEmpty()) {
                continue;
            }
            HubEndpoint ep;
            ep.hostA = n.addressA;
            ep.portA = n.addressA.isEmpty() ? 0 : kDefaultHubPortA;
            ep.hostB = n.addressB;
            ep.portB = n.addressB.isEmpty() ? 0 : kDefaultHubPortB;
            endpoints.append(ep);
        }
    }

    for (int i = 0; i < endpoints.size(); ++i) {
        HubPeer* hub = new HubPeer;
        hub->endpoint = endpoints.at(i);
        hub->planeA.hubIndex = i;
        hub->planeA.plane = 0;
        hub->planeA.host = hub->endpoint.hostA;
        hub->planeA.port = hub->endpoint.portA;
        hub->planeB.hubIndex = i;
        hub->planeB.plane = 1;
        hub->planeB.host = hub->endpoint.hostB;
        hub->planeB.port = hub->endpoint.portB;
        m_hubs.append(hub);
    }
}

void LinkService::abortPlane(PlaneConn* planeConn)
{
    if (planeConn == nullptr) {
        return;
    }
    planeConn->helloAcked = false;
    planeConn->rxBuffer.clear();
    planeConn->connectStartMonoMs = 0;
    planeConn->connectedMonoMs = 0;
    if (planeConn->socket != nullptr) {
        QTcpSocket* sock = planeConn->socket;
        planeConn->socket = nullptr;
        sock->disconnect(this);
        sock->abort();
        sock->deleteLater();
    }
}

void LinkService::checkPlaneTimeouts(qint64 nowMono)
{
    const int hbMs = m_config.heartbeatIntervalMs > 0 ? m_config.heartbeatIntervalMs
                                                      : kDefaultHeartbeatMs;
    const qint64 connectTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);
    const qint64 helloTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);
    const qint64 rxTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);

    for (int i = 0; i < m_hubs.size(); ++i) {
        HubPeer* hub = m_hubs.at(i);
        PlaneConn* planes[2] = {&hub->planeA, &hub->planeB};
        for (int p = 0; p < 2; ++p) {
            PlaneConn* pc = planes[p];
            if (pc->socket == nullptr) {
                continue;
            }
            const QAbstractSocket::SocketState st = pc->socket->state();
            if (st == QAbstractSocket::ConnectingState || st == QAbstractSocket::HostLookupState) {
                if (pc->connectStartMonoMs > 0 && nowMono - pc->connectStartMonoMs > connectTimeoutMs) {
                    abortPlane(pc);
                }
            } else if (st == QAbstractSocket::ConnectedState) {
                if (!pc->helloAcked) {
                    if (pc->connectedMonoMs > 0 && nowMono - pc->connectedMonoMs > helloTimeoutMs) {
                        abortPlane(pc);
                    }
                } else if (pc->lastRxMonoMs > 0 && nowMono - pc->lastRxMonoMs > rxTimeoutMs) {
                    abortPlane(pc);
                }
            }
        }
    }
}

bool LinkService::isPlaneWritable(const PlaneConn& planeConn) const
{
    return planeConn.socket != nullptr &&
           planeConn.socket->state() == QAbstractSocket::ConnectedState && planeConn.helloAcked &&
           planeConn.socket->bytesToWrite() <= kMaxOutboundBytes;
}

bool LinkService::isHubWritable(const HubPeer* hub) const
{
    return hub != nullptr && (isPlaneWritable(hub->planeA) || isPlaneWritable(hub->planeB));
}

bool LinkService::hasHigherConnectedMaster(quint32 epoch) const
{
    for (int i = 0; i < m_hubs.size(); ++i) {
        const HubPeer* hub = m_hubs.at(i);
        if (isHubWritable(hub) && hub->serverRole == rtdb::NodeRoleMaster &&
            hub->roleEpoch > epoch) {
            return true;
        }
    }
    return false;
}

void LinkService::connectPlane(PlaneConn* planeConn)
{
    if (planeConn == nullptr || planeConn->host.isEmpty() || planeConn->port == 0) {
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const int hbMs = m_config.heartbeatIntervalMs > 0 ? m_config.heartbeatIntervalMs
                                                      : kDefaultHeartbeatMs;
    const qint64 connectTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);
    const qint64 helloTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);

    if (planeConn->socket != nullptr) {
        const QAbstractSocket::SocketState st = planeConn->socket->state();
        if (st == QAbstractSocket::ConnectedState) {
            if (!planeConn->helloAcked && planeConn->connectedMonoMs > 0 &&
                nowMono - planeConn->connectedMonoMs > helloTimeoutMs) {
                abortPlane(planeConn);
            } else {
                return;
            }
        } else if (st == QAbstractSocket::ConnectingState ||
                   st == QAbstractSocket::HostLookupState) {
            if (planeConn->connectStartMonoMs > 0 &&
                nowMono - planeConn->connectStartMonoMs > connectTimeoutMs) {
                abortPlane(planeConn);
            } else {
                return;
            }
        } else {
            abortPlane(planeConn);
        }
    }

    planeConn->rxBuffer.clear();
    planeConn->helloAcked = false;
    planeConn->lastConnectAttemptMs = QDateTime::currentMSecsSinceEpoch();
    planeConn->connectStartMonoMs = nowMono;
    planeConn->connectedMonoMs = 0;
    planeConn->lastRxMonoMs = nowMono;

    QTcpSocket* sock = new QTcpSocket(this);
    sock->setProxy(QNetworkProxy::NoProxy);
    sock->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    sock->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    planeConn->socket = sock;

    connect(sock, &QTcpSocket::connected, this,
            [this, planeConn]() { onPlaneConnected(planeConn); });
    connect(sock, &QTcpSocket::readyRead, this,
            [this, planeConn]() { onPlaneReadyRead(planeConn); });
    connect(sock, &QTcpSocket::disconnected, this,
            [this, planeConn]() { onPlaneDisconnected(planeConn); });
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(sock, &QAbstractSocket::errorOccurred, this,
            [planeConn](QAbstractSocket::SocketError) {
                if (planeConn->socket != nullptr &&
                    planeConn->socket->state() != QAbstractSocket::ConnectedState) {
                    planeConn->helloAcked = false;
                }
            });
#else
    connect(sock,
            static_cast<void (QTcpSocket::*)(QAbstractSocket::SocketError)>(
                &QAbstractSocket::error),
            this, [planeConn](QAbstractSocket::SocketError) {
                if (planeConn->socket != nullptr &&
                    planeConn->socket->state() != QAbstractSocket::ConnectedState) {
                    planeConn->helloAcked = false;
                }
            });
#endif

    sock->connectToHost(planeConn->host, planeConn->port);
}

void LinkService::onPlaneConnected(PlaneConn* planeConn)
{
    if (planeConn == nullptr || planeConn->socket == nullptr) {
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    planeConn->connectedMonoMs = nowMono;
    planeConn->lastRxMonoMs = nowMono;
    sendHelloOnPlane(planeConn);
}

void LinkService::sendHelloOnPlane(PlaneConn* planeConn)
{
    if (planeConn == nullptr || planeConn->socket == nullptr ||
        planeConn->socket->state() != QAbstractSocket::ConnectedState) {
        return;
    }
    HelloInfo info;
    info.nodeAliaId = m_bundle.meta.nodeAliaId;
    info.nodeName = m_bundle.meta.nodeName;
    info.bundleId = m_bundle.meta.bundleId;
    info.bundleSha256 = m_bundle.meta.sha256;
    info.dbConfigVersion = m_bundle.meta.dbConfigVersion;
    info.publishedAtUtc = m_bundle.meta.publishedAtUtc;
    info.publisher = m_bundle.meta.publisher;
    info.note = m_bundle.meta.note;
    info.plane = static_cast<int>(planeConn->plane);
    info.portCount = m_bundle.ports.size();
    info.forwardCount = m_bundle.forwards.size();
    info.ownedAnalogCount = static_cast<int>(m_ownedAnalogIds.size());
    info.ownedDigitalCount = static_cast<int>(m_ownedDigitalIds.size());
    info.ownedPowerCount = static_cast<int>(m_ownedPowerIds.size());
    info.ownedAnalogIds = m_ownedAnalogIds;
    info.ownedDigitalIds = m_ownedDigitalIds;
    info.ownedPowerIds = m_ownedPowerIds;
    info.ownedTargets = m_ownedTargets;
    info.bootNonce = m_bootNonce;

    WireFrame frame;
    frame.msgType = MsgHello;
    frame.plane = planeConn->plane;
    frame.seq = ++m_nextTxSeq;
    frame.nodeAliaId = info.nodeAliaId;
    frame.payload = encodeHello(info);
    const QByteArray wire = encodeFrame(frame, m_config.authSecret);
    if (planeConn->socket->write(wire) != wire.size()) {
        abortPlane(planeConn);
    }
}

void LinkService::sendHelloAllConnected()
{
    for (int i = 0; i < m_hubs.size(); ++i) {
        HubPeer* hub = m_hubs.at(i);
        sendHelloOnPlane(&hub->planeA);
        sendHelloOnPlane(&hub->planeB);
    }
}

void LinkService::onPlaneReadyRead(PlaneConn* planeConn)
{
    if (planeConn == nullptr || planeConn->socket == nullptr) {
        return;
    }
    if (planeConn->hubIndex < 0 || planeConn->hubIndex >= m_hubs.size()) {
        return;
    }
    HubPeer* hub = m_hubs.at(planeConn->hubIndex);
    planeConn->rxBuffer.append(planeConn->socket->readAll());
    QVector<WireFrame> frames;
    QString err;
    if (!extractFrames(&planeConn->rxBuffer, m_config.authSecret, &frames, &err)) {
        abortPlane(planeConn);
        return;
    }
    for (int i = 0; i < frames.size(); ++i) {
        if (!m_running || planeConn->socket == nullptr) {
            return;
        }
        handleFrame(hub, planeConn, frames.at(i));
    }
}

void LinkService::onPlaneDisconnected(PlaneConn* planeConn)
{
    if (planeConn == nullptr) {
        return;
    }
    planeConn->helloAcked = false;
    planeConn->rxBuffer.clear();
}

bool LinkService::recordAndCheckDuplicate(HubPeer* hub, quint64 seq)
{
    if (seq == 0) {
        return false;
    }
    if (hub->seenSeqs.contains(seq)) {
        ++hub->dedupDrops;
        return true;
    }
    hub->seenSeqs.insert(seq);
    hub->seenOrder.push_back(seq);
    while (hub->seenOrder.size() > kMaxDedupWindow) {
        hub->seenSeqs.remove(hub->seenOrder.front());
        hub->seenOrder.pop_front();
    }
    return false;
}

void LinkService::syncServerRoleEpoch(HubPeer* sourceHub, int serverRole, quint32 roleEpoch,
                                      bool fromHelloAck)
{
    if (m_rtdb == nullptr || !m_rtdb->isOpen() || sourceHub == nullptr) {
        return;
    }
    // 忽略备机以及启动未决瞬态 NodeRoleUnknown(epoch=0) 的心跳，防止双中心与主中心任期交替震荡清空自动遥调。
    if (serverRole != rtdb::NodeRoleMaster || roleEpoch == 0u) {
        return;
    }
    if (sourceHub != pickActiveHub()) {
        return;
    }
    const bool advance = (roleEpoch > m_lastLocalRoleEpoch);
    const bool clusterRebooted =
        fromHelloAck && roleEpoch != m_lastLocalRoleEpoch && !hasHigherConnectedMaster(roleEpoch);
    if (advance || clusterRebooted) {
        const std::int64_t nowMono = rtdb::RtdbMng::monotonicNowMs();
        // 同步中心主机任期号到前置本机实时库（单机不启用租约过期冻结，仅用于剔除旧任期自动遥调）。
        m_rtdb->publishNodeRole(rtdb::NodeRoleMaster, roleEpoch, nowMono + 60000, false);
        m_rtdb->invalidateAutoSetpointsForEpoch(roleEpoch, nowMono);
        m_lastLocalRoleEpoch = roleEpoch;
    }
}

void LinkService::handleFrame(HubPeer* hub, PlaneConn* planeConn, const WireFrame& frame)
{
    planeConn->lastRxMonoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    hub->lastRxUtcMs = QDateTime::currentMSecsSinceEpoch();
    ++hub->rxFrames;

    if (frame.msgType == MsgHelloAck) {
        HelloAckInfo ack;
        if (decodeHelloAck(frame.payload, &ack)) {
            if (!ack.accepted) {
                abortPlane(planeConn);
                return;
            }
            if (ack.serverBootNonce != 0 && hub->serverBootNonce != 0 &&
                ack.serverBootNonce != hub->serverBootNonce) {
                // 中心汇聚服务发生快速重启：清理对侧平面残留半开连接并重置去重窗，强制触发全量对账。
                PlaneConn* otherPlane = (planeConn->plane == 0) ? &hub->planeB : &hub->planeA;
                if (otherPlane->socket != nullptr && otherPlane->helloAcked) {
                    abortPlane(otherPlane);
                }
                hub->seenSeqs.clear();
                hub->seenOrder.clear();
            }
            if (ack.serverBootNonce != 0) {
                hub->serverBootNonce = ack.serverBootNonce;
            }
            planeConn->helloAcked = true;
            hub->serverRole = ack.serverRole;
            hub->roleEpoch = ack.roleEpoch;
            syncServerRoleEpoch(hub, ack.serverRole, ack.roleEpoch, true);
            m_forceReconcile = true;
            if (m_running) {
                onScanTick();
            }
        }
        return;
    }

    if (frame.msgType == MsgHeartbeat) {
        HeartbeatInfo hb;
        if (decodeHeartbeat(frame.payload, &hb)) {
            hub->serverRole = hb.role;
            hub->roleEpoch = hb.roleEpoch;
            syncServerRoleEpoch(hub, hb.role, hb.roleEpoch, false);
        }
        return;
    }

    // A/B 双网下行同序号帧去重，避免重复执行遥控、自动遥调或配置包覆盖。
    if (recordAndCheckDuplicate(hub, frame.seq)) {
        return;
    }

    switch (frame.msgType) {
    case MsgControlDown: {
        HubPeer* active = pickActiveHub();
        if (hub->serverRole == rtdb::NodeRoleStandby ||
            (active != nullptr && active != hub && active->serverRole == rtdb::NodeRoleMaster)) {
            break;
        }
        rtdb::CommandValue cmd;
        if (decodeCommandValue(frame.payload, &cmd) && m_rtdb != nullptr && m_rtdb->isOpen()) {
            m_rtdb->writeControlDown(cmd);
        }
        break;
    }
    case MsgControlResultDown: {
        HubPeer* active = pickActiveHub();
        if (hub->serverRole == rtdb::NodeRoleStandby ||
            (active != nullptr && active != hub && active->serverRole == rtdb::NodeRoleMaster)) {
            break;
        }
        rtdb::ControlResult res;
        if (decodeControlResult(frame.payload, &res) && m_rtdb != nullptr && m_rtdb->isOpen()) {
            m_rtdb->writeControlResult(res);
        }
        break;
    }
    case MsgAutoSetpointDown: {
        HubPeer* active = pickActiveHub();
        if (hub->serverRole == rtdb::NodeRoleStandby ||
            (active != nullptr && active != hub && active->serverRole == rtdb::NodeRoleMaster)) {
            break;
        }
        handleAutoSetpointDown(hub, frame.payload);
        break;
    }
    case MsgDeployBundle:
        handleDeployBundle(hub, frame.payload);
        break;
    case MsgRollbackBundle:
        handleRollbackBundle(hub, frame.payload);
        break;
    default:
        break;
    }
}

LinkService::HubPeer* LinkService::pickActiveHub()
{
    HubPeer* bestMaster = nullptr;
    HubPeer* fallback = nullptr;
    for (int i = 0; i < m_hubs.size(); ++i) {
        HubPeer* hub = m_hubs.at(i);
        const bool upA = isPlaneWritable(hub->planeA);
        const bool upB = isPlaneWritable(hub->planeB);
        if (!upA && !upB) {
            continue;
        }
        if (hub->serverRole == rtdb::NodeRoleMaster) {
            if (bestMaster == nullptr || hub->roleEpoch > bestMaster->roleEpoch) {
                bestMaster = hub;
            }
        } else if (hub->serverRole == rtdb::NodeRoleUnknown && fallback == nullptr) {
            fallback = hub;
        }
    }
    return bestMaster != nullptr ? bestMaster : fallback;
}

bool LinkService::sendToHub(HubPeer* hub, quint8 msgType, const QByteArray& payload)
{
    if (hub == nullptr) {
        return false;
    }
    const quint64 seq = ++m_nextTxSeq;
    const qint64 nodeId = m_bundle.meta.nodeAliaId;
    bool sentAny = false;
    if (isPlaneWritable(hub->planeA)) {
        WireFrame f;
        f.msgType = msgType;
        f.plane = 0;
        f.seq = seq;
        f.nodeAliaId = nodeId;
        f.payload = payload;
        const QByteArray wire = encodeFrame(f, m_config.authSecret);
        if (hub->planeA.socket->write(wire) == wire.size()) {
            ++hub->txFrames;
            sentAny = true;
        } else {
            abortPlane(&hub->planeA);
        }
    }
    if (isPlaneWritable(hub->planeB)) {
        WireFrame f;
        f.msgType = msgType;
        f.plane = 1;
        f.seq = seq;
        f.nodeAliaId = nodeId;
        f.payload = payload;
        const QByteArray wire = encodeFrame(f, m_config.authSecret);
        if (hub->planeB.socket->write(wire) == wire.size()) {
            ++hub->txFrames;
            sentAny = true;
        } else {
            abortPlane(&hub->planeB);
        }
    }
    return sentAny;
}

void LinkService::onScanTick()
{
    if (!m_running || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    checkPlaneTimeouts(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()));
    const std::uint64_t curOverflowGen = m_rtdb->overflowGeneration();
    if (curOverflowGen != m_lastOverflowGen) {
        m_lastOverflowGen = curOverflowGen;
        m_forceReconcile = true;
    }
    HubPeer* activeHub = pickActiveHub();
    if (activeHub != nullptr && activeHub != m_lastActiveHub) {
        m_lastActiveHub = activeHub;
        m_forceReconcile = true;
    } else if (activeHub == nullptr) {
        m_lastActiveHub = nullptr;
    }
    pumpTelemetry(activeHub);
    if (activeHub != nullptr && isHubWritable(activeHub)) {
        pumpCommandsAndResults(activeHub);
        pumpAutoSetpointAcks(activeHub);
        if (m_forceReconcile) {
            if (sendFullReconcile(activeHub)) {
                m_forceReconcile = false;
            }
        }
    }
}

void LinkService::pumpTelemetry(HubPeer* activeHub)
{
    // 无论中心是否在线都排空本机 YC/YX/YM 队列（防止前置采集因队列满告警）；
    // 断线期间的值保留在本机断面中，重连后由 sendFullReconcile 全量补齐。
    // SOE 队列只在中心在线时才出队，断线期间留在本机实时库中无丢缓冲。
    std::vector<rtdb::AnalogValue> ycRaw;
    std::vector<rtdb::DigitalValue> yxRaw;
    std::vector<rtdb::PowerValue> ymRaw;
    m_rtdb->popYcBatch(&ycRaw, 1024);
    m_rtdb->popYxBatch(&yxRaw, 1024);
    m_rtdb->popYmBatch(&ymRaw, 512);

    if (activeHub == nullptr || !isHubWritable(activeHub)) {
        if (!ycRaw.empty() || !yxRaw.empty() || !ymRaw.empty()) {
            m_forceReconcile = true;
        }
        return;
    }

    TelemetryBatch batch;
    if (!ycRaw.empty()) {
        QHash<qint64, std::size_t> pos;
        pos.reserve(static_cast<int>(ycRaw.size()));
        for (std::size_t i = 0; i < ycRaw.size(); ++i) {
            const qint64 id = ycRaw[i].YCSIGNALID;
            const QHash<qint64, std::size_t>::const_iterator found = pos.constFind(id);
            if (found != pos.constEnd()) {
                batch.analogs[found.value()] = ycRaw[i];
            } else {
                pos.insert(id, batch.analogs.size());
                batch.analogs.push_back(ycRaw[i]);
            }
        }
    }
    if (!yxRaw.empty()) {
        QHash<qint64, std::size_t> pos;
        pos.reserve(static_cast<int>(yxRaw.size()));
        for (std::size_t i = 0; i < yxRaw.size(); ++i) {
            const qint64 id = yxRaw[i].YXSIGNALID;
            const QHash<qint64, std::size_t>::const_iterator found = pos.constFind(id);
            if (found != pos.constEnd()) {
                batch.digitals[found.value()] = yxRaw[i];
            } else {
                pos.insert(id, batch.digitals.size());
                batch.digitals.push_back(yxRaw[i]);
            }
        }
    }
    if (!ymRaw.empty()) {
        QHash<qint64, std::size_t> pos;
        pos.reserve(static_cast<int>(ymRaw.size()));
        for (std::size_t i = 0; i < ymRaw.size(); ++i) {
            const qint64 id = ymRaw[i].YMSIGNALID;
            const QHash<qint64, std::size_t>::const_iterator found = pos.constFind(id);
            if (found != pos.constEnd()) {
                batch.powers[found.value()] = ymRaw[i];
            } else {
                pos.insert(id, batch.powers.size());
                batch.powers.push_back(ymRaw[i]);
            }
        }
    }

    while (!m_pendingSoes.empty() && batch.soes.size() < 512) {
        batch.soes.push_back(m_pendingSoes.front());
        m_pendingSoes.pop_front();
    }
    if (batch.soes.size() < 512) {
        std::vector<rtdb::SoeValue> freshSoes;
        m_rtdb->popSoeBatch(&freshSoes, static_cast<int>(512 - batch.soes.size()));
        batch.soes.insert(batch.soes.end(), freshSoes.begin(), freshSoes.end());
    }
    if (!batch.isEmpty()) {
        if (!sendToHub(activeHub, MsgTelemetryBatch, encodeTelemetryBatch(batch))) {
            // 发送失败或瞬时断链：回滚本批 SOE 至重发队列首部，并置全量对账标志补发 YC/YX/YM。
            for (std::size_t i = batch.soes.size(); i > 0; --i) {
                if (m_pendingSoes.size() >= kMaxPendingSoes) {
                    m_pendingSoes.pop_back();
                }
                m_pendingSoes.push_front(batch.soes[i - 1]);
            }
            m_forceReconcile = true;
        }
    }
}

void LinkService::pumpCommandsAndResults(HubPeer* activeHub)
{
    for (int i = 0; i < 64; ++i) {
        if (!isHubWritable(activeHub)) {
            break;
        }
        rtdb::CommandValue cmd = rtdb::CommandValue::empty();
        if (!m_pendingCommandsUp.empty()) {
            cmd = m_pendingCommandsUp.front();
            m_pendingCommandsUp.pop_front();
        } else if (!m_rtdb->popCommand(&cmd)) {
            break;
        }
        if (!sendToHub(activeHub, MsgCommandUp, encodeCommandValue(cmd))) {
            if (m_pendingCommandsUp.size() < kMaxPendingControlItems) {
                m_pendingCommandsUp.push_front(cmd);
            }
            break;
        }
    }
    for (int i = 0; i < 64; ++i) {
        if (!isHubWritable(activeHub)) {
            break;
        }
        rtdb::ControlResult res = rtdb::ControlResult::empty();
        if (!m_pendingResultsUp.empty()) {
            res = m_pendingResultsUp.front();
            m_pendingResultsUp.pop_front();
        } else if (!m_rtdb->popControlResult(&res)) {
            break;
        }
        // 只上送前置装置回执；SCADA 结论（ControlResultSourceScada）由本机转发通道经只读游标消费，不回传。
        if (res.source == rtdb::ControlResultSourceFront) {
            if (!sendToHub(activeHub, MsgControlResultUp, encodeControlResult(res))) {
                if (m_pendingResultsUp.size() < kMaxPendingControlItems) {
                    m_pendingResultsUp.push_front(res);
                }
                break;
            }
        }
    }
}

void LinkService::pumpAutoSetpointAcks(HubPeer* activeHub)
{
    if (m_autoTracked.isEmpty() || !isHubWritable(activeHub)) {
        return;
    }
    struct PendingAckCommit {
        TargetKeyPair key;
        quint64 localSeq;
        qint32 state;
    };
    std::vector<AutoSetpointAckItem> acks;
    std::vector<PendingAckCommit> commits;
    for (QMap<TargetKeyPair, AutoTrackEntry>::iterator it = m_autoTracked.begin();
         it != m_autoTracked.end(); ++it) {
        AutoTrackEntry& entry = it.value();
        rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
        rtdb::AutoSetpointResponse resp = rtdb::AutoSetpointResponse::empty();
        if (!m_rtdb->readAutoSetpoint(it.key().first, it.key().second, &req, &resp)) {
            continue;
        }
        if (resp.ackReqSeq != entry.localReqSeq || resp.state == rtdb::AutoIdle) {
            continue;
        }
        if (resp.ackReqSeq == entry.lastAckedLocalSeq && resp.state == entry.lastAckedState) {
            continue;
        }
        AutoSetpointAckItem item;
        item.targetKind = it.key().first;
        item.targetId = it.key().second;
        item.response = resp;
        // 映射回中心实时库的 reqSeq，确保中心 AGVC/EMS 能精确匹配回执。
        item.response.ackReqSeq = entry.serverReqSeq;
        acks.push_back(item);
        PendingAckCommit commit;
        commit.key = it.key();
        commit.localSeq = resp.ackReqSeq;
        commit.state = resp.state;
        commits.push_back(commit);
    }
    if (!acks.empty() &&
        sendToHub(activeHub, MsgAutoSetpointAckUp, encodeAutoSetpointAcks(acks))) {
        for (std::size_t i = 0; i < commits.size(); ++i) {
            QMap<TargetKeyPair, AutoTrackEntry>::iterator found =
                m_autoTracked.find(commits[i].key);
            if (found != m_autoTracked.end()) {
                found.value().lastAckedLocalSeq = commits[i].localSeq;
                found.value().lastAckedState = commits[i].state;
            }
        }
    }
}

bool LinkService::sendFullReconcile(HubPeer* activeHub)
{
    if (activeHub == nullptr || !isHubWritable(activeHub) || m_rtdb == nullptr ||
        !m_rtdb->isOpen()) {
        return false;
    }
    for (std::size_t off = 0; off < m_ownedAnalogIds.size(); off += kReconcileChunk) {
        const std::size_t end = std::min(m_ownedAnalogIds.size(), off + kReconcileChunk);
        const std::vector<std::int64_t> slice(m_ownedAnalogIds.begin() + off,
                                              m_ownedAnalogIds.begin() + end);
        std::vector<rtdb::AnalogValue> vals;
        std::vector<bool> found;
        if (m_rtdb->readYcBatch(slice, &vals, &found) > 0) {
            TelemetryBatch batch;
            for (std::size_t i = 0; i < vals.size(); ++i) {
                if (i < found.size() && found[i]) {
                    batch.analogs.push_back(vals[i]);
                }
            }
            if (!batch.isEmpty() &&
                !sendToHub(activeHub, MsgTelemetryBatch, encodeTelemetryBatch(batch))) {
                return false;
            }
        }
    }
    for (std::size_t off = 0; off < m_ownedDigitalIds.size(); off += kReconcileChunk) {
        const std::size_t end = std::min(m_ownedDigitalIds.size(), off + kReconcileChunk);
        const std::vector<std::int64_t> slice(m_ownedDigitalIds.begin() + off,
                                              m_ownedDigitalIds.begin() + end);
        std::vector<rtdb::DigitalValue> vals;
        std::vector<bool> found;
        if (m_rtdb->readYxBatch(slice, &vals, &found) > 0) {
            TelemetryBatch batch;
            for (std::size_t i = 0; i < vals.size(); ++i) {
                if (i < found.size() && found[i]) {
                    batch.digitals.push_back(vals[i]);
                }
            }
            if (!batch.isEmpty() &&
                !sendToHub(activeHub, MsgTelemetryBatch, encodeTelemetryBatch(batch))) {
                return false;
            }
        }
    }
    for (std::size_t off = 0; off < m_ownedPowerIds.size(); off += kReconcileChunk) {
        const std::size_t end = std::min(m_ownedPowerIds.size(), off + kReconcileChunk);
        const std::vector<std::int64_t> slice(m_ownedPowerIds.begin() + off,
                                              m_ownedPowerIds.begin() + end);
        std::vector<rtdb::PowerValue> vals;
        std::vector<bool> found;
        if (m_rtdb->readPowerBatch(slice, &vals, &found) > 0) {
            TelemetryBatch batch;
            for (std::size_t i = 0; i < vals.size(); ++i) {
                if (i < found.size() && found[i]) {
                    batch.powers.push_back(vals[i]);
                }
            }
            if (!batch.isEmpty() &&
                !sendToHub(activeHub, MsgTelemetryBatch, encodeTelemetryBatch(batch))) {
                return false;
            }
        }
    }
    return true;
}

void LinkService::handleAutoSetpointDown(HubPeer* hub, const QByteArray& payload)
{
    if (m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    std::vector<rtdb::AutoSetpointRequest> reqs;
    if (!decodeAutoSetpoints(payload, &reqs) || reqs.empty()) {
        return;
    }

    const std::int64_t fepMonoNow = rtdb::RtdbMng::monotonicNowMs();
    std::vector<quint64> serverSeqs(reqs.size(), 0u);
    std::vector<rtdb::AutoSetpointRequest> localReqs = reqs;
    for (std::size_t i = 0; i < localReqs.size(); ++i) {
        serverSeqs[i] = localReqs[i].reqSeq;
        if (localReqs[i].validUntilMonoMs > 0) {
            // 线上传来的正值是剩余 TTL（毫秒），换算为本机单调时钟截止时刻。
            localReqs[i].validUntilMonoMs = fepMonoNow + localReqs[i].validUntilMonoMs;
        }
        if (hub->serverRole == rtdb::NodeRoleMaster &&
            localReqs[i].issuerEpoch > m_lastLocalRoleEpoch) {
            syncServerRoleEpoch(hub, hub->serverRole, localReqs[i].issuerEpoch, false);
        }
    }

    std::vector<rtdb::WriteStatus> statuses;
    m_rtdb->writeAutoSetpoints(&localReqs, &statuses);

    std::vector<AutoSetpointAckItem> immediateRejects;
    for (std::size_t i = 0; i < localReqs.size(); ++i) {
        const rtdb::WriteStatus st = (i < statuses.size()) ? statuses[i] : rtdb::kSystemError;
        if (st == rtdb::kOk && localReqs[i].reqSeq > 0) {
            const TargetKeyPair key(localReqs[i].targetKind, localReqs[i].targetId);
            AutoTrackEntry entry;
            entry.serverReqSeq = serverSeqs[i];
            entry.localReqSeq = localReqs[i].reqSeq;
            entry.lastAckedLocalSeq = 0;
            entry.lastAckedState = rtdb::AutoIdle;
            m_autoTracked.insert(key, entry);
        } else {
            AutoSetpointAckItem item;
            item.targetKind = localReqs[i].targetKind;
            item.targetId = localReqs[i].targetId;
            item.response.ackReqSeq = serverSeqs[i];
            item.response.state = rtdb::AutoFailed;
            item.response.resultCode = 1;
            item.response.ackMonoMs = fepMonoNow;
            immediateRejects.push_back(item);
        }
    }
    if (!immediateRejects.empty()) {
        sendToHub(hub, MsgAutoSetpointAckUp, encodeAutoSetpointAcks(immediateRejects));
    }
}

void LinkService::publishLocalConfigStamp(qint64 dbConfigVersion)
{
    if (m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    std::int64_t stampVersion = static_cast<std::int64_t>(dbConfigVersion);
    const rtdb::ConfigStamp cur = m_rtdb->configStamp();
    if (cur.generation != 0u && cur.version == stampVersion) {
        // 保证每次显式下发或回滚都能推进 generation，触发本机 arp_mod_front 与 arp_fep_view 热重载。
        stampVersion = (cur.version >= 0) ? (cur.version + 1) : 1;
    }
    m_rtdb->publishConfigVersion(stampVersion);
}

void LinkService::handleDeployBundle(HubPeer* hub, const QByteArray& payload)
{
    quint64 opId = 0;
    QByteArray rawBytes;
    if (!decodeDeployBundle(payload, &opId, &rawBytes)) {
        return;
    }
    DeployAckInfo ack;
    ack.opId = opId;

    front::FepBundle probe;
    QString err;
    if (!front::FepBundle::decode(rawBytes, &probe, &err)) {
        ack.ok = false;
        ack.error = err;
        sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
        return;
    }
    if (probe.meta.nodeAliaId <= 0 || probe.meta.nodeAliaId != m_bundle.meta.nodeAliaId) {
        ack.ok = false;
        ack.error = QStringLiteral("配置包目标节点 %1 与本机节点 %2 不符")
                        .arg(probe.meta.nodeAliaId)
                        .arg(m_bundle.meta.nodeAliaId);
        sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
        return;
    }

    front::FepBundle applied;
    if (!m_store || !m_store->applyBytes(rawBytes, &applied, &err)) {
        ack.ok = false;
        ack.error = err.isEmpty() ? QStringLiteral("原子写入前置配置包失败") : err;
        sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
        return;
    }

    m_bundle = applied;
    rebuildOwnedSets();
    publishLocalConfigStamp(m_bundle.meta.dbConfigVersion);
    m_forceReconcile = true;
    m_lastDeployUtcMs = QDateTime::currentMSecsSinceEpoch();
    m_lastDeploySummary = QStringLiteral("显式下发成功（v%1）").arg(m_bundle.meta.dbConfigVersion);

    ack.ok = true;
    ack.bundleId = m_bundle.meta.bundleId;
    ack.bundleSha256 = m_bundle.meta.sha256;
    ack.dbConfigVersion = m_bundle.meta.dbConfigVersion;
    ack.publishedAtUtc = m_bundle.meta.publishedAtUtc;
    sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
    sendHelloAllConnected();
}

void LinkService::handleRollbackBundle(HubPeer* hub, const QByteArray& payload)
{
    quint64 opId = 0;
    if (!decodeRollbackBundle(payload, &opId)) {
        return;
    }
    DeployAckInfo ack;
    ack.opId = opId;

    front::FepBundle restored;
    QString err;
    if (!m_store || !m_store->rollback(&restored, &err)) {
        ack.ok = false;
        ack.error = err.isEmpty() ? QStringLiteral("前置配置包回滚失败") : err;
        sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
        return;
    }
    if (restored.meta.nodeAliaId != m_bundle.meta.nodeAliaId) {
        // 回滚出的旧包不属于本机节点（或未配 NODEALIAID）：不启用，继续按当前包运行并报错。
        ack.ok = false;
        ack.error = QStringLiteral("回滚包的节点 %1 与本机节点 %2 不符，未启用")
                        .arg(restored.meta.nodeAliaId)
                        .arg(m_bundle.meta.nodeAliaId);
        sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
        return;
    }

    m_bundle = restored;
    rebuildOwnedSets();
    publishLocalConfigStamp(m_bundle.meta.dbConfigVersion);
    m_forceReconcile = true;
    m_lastDeployUtcMs = QDateTime::currentMSecsSinceEpoch();
    m_lastDeploySummary = QStringLiteral("一键回滚成功（v%1）").arg(m_bundle.meta.dbConfigVersion);

    ack.ok = true;
    ack.bundleId = m_bundle.meta.bundleId;
    ack.bundleSha256 = m_bundle.meta.sha256;
    ack.dbConfigVersion = m_bundle.meta.dbConfigVersion;
    ack.publishedAtUtc = m_bundle.meta.publishedAtUtc;
    sendToHub(hub, MsgDeployAck, encodeDeployAck(ack));
    sendHelloAllConnected();
}

void LinkService::onReconcileTick()
{
    if (!m_running || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    checkPlaneTimeouts(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()));
    const std::uint64_t curOverflowGen = m_rtdb->overflowGeneration();
    if (curOverflowGen != m_lastOverflowGen) {
        m_lastOverflowGen = curOverflowGen;
        m_forceReconcile = true;
    }
    HubPeer* activeHub = pickActiveHub();
    if (activeHub != nullptr) {
        if (!sendFullReconcile(activeHub)) {
            m_forceReconcile = true;
        }
    }
}

void LinkService::onHeartbeatTick()
{
    if (!m_running || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    checkPlaneTimeouts(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()));
    HeartbeatInfo hb;
    hb.utcMs = QDateTime::currentMSecsSinceEpoch();
    hb.role = m_rtdb->effectiveNodeRole();
    hb.roleEpoch = static_cast<quint32>(m_rtdb->roleEpoch());
    hb.dataBeatMs = m_rtdb->dataBeatMs();
    const QByteArray payload = encodeHeartbeat(hb);
    for (int i = 0; i < m_hubs.size(); ++i) {
        sendToHub(m_hubs.at(i), MsgHeartbeat, payload);
    }
}

void LinkService::onReconnectTick()
{
    if (!m_running) {
        return;
    }
    for (int i = 0; i < m_hubs.size(); ++i) {
        HubPeer* hub = m_hubs.at(i);
        connectPlane(&hub->planeA);
        connectPlane(&hub->planeB);
    }
}

void LinkService::onNewStatusConnection()
{
    while (m_statusServer.hasPendingConnections()) {
        QLocalSocket* socket = m_statusServer.nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        StatusConn* conn = new StatusConn;
        conn->socket = socket;
        m_statusConns.insert(socket, conn);
        connect(socket, &QLocalSocket::readyRead, this,
                [this, socket]() { onStatusReadyRead(socket); });
        connect(socket, &QLocalSocket::disconnected, this,
                [this, socket]() { onStatusDisconnected(socket); });
    }
}

void LinkService::onStatusReadyRead(QLocalSocket* socket)
{
    StatusConn* conn = m_statusConns.value(socket, nullptr);
    if (conn == nullptr) {
        return;
    }
    conn->rxBuffer.append(socket->readAll());
    QVector<QJsonObject> packets;
    QString err;
    if (!extractLocalPackets(&conn->rxBuffer, &packets, &err)) {
        QJsonObject fail;
        fail.insert(QStringLiteral("ok"), false);
        fail.insert(QStringLiteral("error"), err);
        socket->write(encodeLocalPacket(fail));
        socket->disconnectFromServer();
        return;
    }
    for (int i = 0; i < packets.size(); ++i) {
        const QString op = packets.at(i).value(QStringLiteral("op")).toString();
        if (op == QStringLiteral("status")) {
            socket->write(encodeLocalPacket(linkStatusToJson(statusSnapshot())));
        } else {
            QJsonObject fail;
            fail.insert(QStringLiteral("ok"), false);
            fail.insert(QStringLiteral("error"),
                        QStringLiteral("本机状态通道仅支持只读 status 查询：%1").arg(op));
            socket->write(encodeLocalPacket(fail));
        }
        socket->flush();
    }
}

void LinkService::onStatusDisconnected(QLocalSocket* socket)
{
    StatusConn* conn = m_statusConns.take(socket);
    delete conn;
    if (socket != nullptr) {
        socket->deleteLater();
    }
}

}  // namespace fep
}  // namespace arp
