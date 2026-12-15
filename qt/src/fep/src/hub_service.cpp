#include "arp/fep/hub_service.h"

#include "arp/front/control_audit_log.h"
#include "arp/front/fep_bundle.h"

#include <QtCore/QDateTime>
#include <QtCore/QRandomGenerator>
#include <QtNetwork/QHostAddress>

#include <algorithm>
#include <atomic>

namespace arp {
namespace fep {

namespace {

const std::size_t kMaxDedupWindow = 4096;
const qint64 kCommandOriginTtlMs = 120000;
const int kMaxCommandOrigins = 4096;
const qint64 kMaxOutboundBytes = 16LL * 1024LL * 1024LL;
const std::size_t kMaxPendingControlDown = 1024;

quint64 generateHubBootNonce()
{
    static std::atomic<quint64> s_seq(0);
    const quint64 seq = ++s_seq;
    quint64 nonce = (static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) << 20) ^
                    QRandomGenerator::global()->generate64() ^ (seq * 0x517CC1B727220A95ULL);
    if (nonce == 0) {
        nonce = seq != 0 ? seq : 1u;
    }
    return nonce;
}

bool targetKeyLess(const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b)
{
    if (a.targetKind != b.targetKind) {
        return a.targetKind < b.targetKind;
    }
    return a.targetId < b.targetId;
}

bool targetKeyEqual(const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b)
{
    return a.targetKind == b.targetKind && a.targetId == b.targetId;
}

QHostAddress parseListenAddress(const QString& text)
{
    if (text.trimmed().isEmpty()) {
        return QHostAddress::Any;
    }
    QHostAddress addr;
    if (addr.setAddress(text.trimmed())) {
        return addr;
    }
    return QHostAddress::Any;
}

}  // namespace

HubService::HubService(QObject* parent)
    : QObject(parent)
    , m_config()
    , m_rtdb(nullptr)
    , m_ownsRtdbAttach(false)
    , m_sink()
    , m_running(false)
    , m_serverA(this)
    , m_serverB(this)
    , m_controlServer(this)
    , m_pumpTimer(this)
    , m_heartbeatTimer(this)
    , m_tcpConns()
    , m_peers()
    , m_controlConns()
    , m_pendingDeploys()
    , m_commandOrigins()
    , m_scadaResultCursor()
    , m_lastAutoSeq(0)
    , m_nextDeployOpId(1)
    , m_serverBootNonce(0)
{
    connect(&m_serverA, &QTcpServer::newConnection, this, &HubService::onNewConnectionA);
    connect(&m_serverB, &QTcpServer::newConnection, this, &HubService::onNewConnectionB);
    connect(&m_controlServer, &QLocalServer::newConnection, this,
            &HubService::onNewControlConnection);
    connect(&m_pumpTimer, &QTimer::timeout, this, &HubService::onPumpTick);
    connect(&m_heartbeatTimer, &QTimer::timeout, this, &HubService::onHeartbeatTick);
}

HubService::~HubService()
{
    stop();
}

bool HubService::start(const HubConfig& config, QString* error, rtdb::RtdbMng* externalRtdb)
{
    if (m_running) {
        stop();
    }
    m_config = config;
    if (m_config.authSecret.isEmpty()) {
        m_config.authSecret = envAuthSecret();
    }
    if (m_config.controlSocketName.isEmpty() && !m_config.instanceName.isEmpty()) {
        m_config.controlSocketName = hubControlName(m_config.instanceName);
    }

    m_rtdb = externalRtdb != nullptr ? externalRtdb : &rtdb::RtdbMng::instance();
    m_ownsRtdbAttach = false;
    if (m_config.attachRtdb) {
        if (m_config.instanceName.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("实时库实例名不能为空");
            }
            return false;
        }
        const rtdb::WriteStatus st = m_rtdb->attachShared(m_config.instanceName.toStdString());
        if (st != rtdb::kOk && st != rtdb::kAlreadyOpen) {
            if (error != nullptr) {
                *error = QStringLiteral("附着中心实时库 %1 失败（状态 %2）")
                             .arg(m_config.instanceName)
                             .arg(static_cast<int>(st));
            }
            return false;
        }
        m_ownsRtdbAttach = (st == rtdb::kOk);
    } else if (!m_rtdb->isOpen()) {
        if (error != nullptr) {
            *error = QStringLiteral("中心实时库未打开");
        }
        return false;
    }

    m_sink.reset(new front::RtdbSink(m_rtdb));
    m_scadaResultCursor = m_rtdb->cursorAtEnd(rtdb::kQueueControlResult);
    m_lastAutoSeq = m_rtdb->autoSetpointSeq();
    m_serverBootNonce = generateHubBootNonce();

    if (!m_serverA.listen(parseListenAddress(m_config.listenAddressA), m_config.portA)) {
        if (error != nullptr) {
            *error = QStringLiteral("监听 A 网端口 %1 失败：%2")
                         .arg(m_config.portA)
                         .arg(m_serverA.errorString());
        }
        stop();
        return false;
    }

    if (m_config.enablePlaneB) {
        if (!m_serverB.listen(parseListenAddress(m_config.listenAddressB), m_config.portB)) {
            if (error != nullptr) {
                *error = QStringLiteral("监听 B 网端口 %1 失败：%2")
                             .arg(m_config.portB)
                             .arg(m_serverB.errorString());
            }
            stop();
            return false;
        }
    }

    if (!m_config.controlSocketName.isEmpty()) {
        QLocalServer::removeServer(m_config.controlSocketName);
        if (!m_controlServer.listen(m_config.controlSocketName)) {
            if (error != nullptr) {
                *error = QStringLiteral("监听本机管理通道 %1 失败：%2")
                             .arg(m_config.controlSocketName, m_controlServer.errorString());
            }
            stop();
            return false;
        }
    }

    m_pumpTimer.start(m_config.pumpIntervalMs > 0 ? m_config.pumpIntervalMs : 20);
    m_heartbeatTimer.start(m_config.heartbeatIntervalMs > 0 ? m_config.heartbeatIntervalMs
                                                            : kDefaultHeartbeatMs);
    m_running = true;
    return true;
}

void HubService::stop()
{
    m_pumpTimer.stop();
    m_heartbeatTimer.stop();
    m_running = false;

    const QList<quint64> pendingIds = m_pendingDeploys.keys();
    for (int i = 0; i < pendingIds.size(); ++i) {
        HubDeployResult cancelled;
        cancelled.ok = false;
        cancelled.error = QStringLiteral("汇聚服务正在停止");
        finishPendingDeploy(pendingIds.at(i), cancelled);
    }

    const QList<QLocalSocket*> ctlSockets = m_controlConns.keys();
    for (int i = 0; i < ctlSockets.size(); ++i) {
        QLocalSocket* s = ctlSockets.at(i);
        ControlConn* c = m_controlConns.take(s);
        delete c;
        if (s != nullptr) {
            s->disconnect(this);
            s->abort();
            s->deleteLater();
        }
    }
    if (m_controlServer.isListening()) {
        m_controlServer.close();
    }

    const QList<QTcpSocket*> tcpSockets = m_tcpConns.keys();
    for (int i = 0; i < tcpSockets.size(); ++i) {
        QTcpSocket* s = tcpSockets.at(i);
        TcpConn* c = m_tcpConns.take(s);
        delete c;
        if (s != nullptr) {
            s->disconnect(this);
            s->abort();
            s->deleteLater();
        }
    }
    const QList<qint64> peerIds = m_peers.keys();
    for (int i = 0; i < peerIds.size(); ++i) {
        delete m_peers.take(peerIds.at(i));
    }
    m_commandOrigins.clear();

    if (m_serverA.isListening()) {
        m_serverA.close();
    }
    if (m_serverB.isListening()) {
        m_serverB.close();
    }
    m_sink.reset();
    if (m_ownsRtdbAttach && m_rtdb != nullptr) {
        m_rtdb->close();
    }
    m_ownsRtdbAttach = false;
    m_rtdb = nullptr;
}

bool HubService::isRunning() const
{
    return m_running;
}

quint16 HubService::listenPortA() const
{
    return m_serverA.isListening() ? m_serverA.serverPort() : 0;
}

quint16 HubService::listenPortB() const
{
    return m_serverB.isListening() ? m_serverB.serverPort() : 0;
}

QString HubService::controlSocketName() const
{
    return m_controlServer.isListening() ? m_config.controlSocketName : QString();
}

HubStatusSnapshot HubService::statusSnapshot() const
{
    HubStatusSnapshot snap;
    snap.serverNodeName = m_config.serverNodeName;
    if (m_rtdb != nullptr && m_rtdb->isOpen()) {
        snap.serverRole = m_rtdb->effectiveNodeRole();
        snap.roleEpoch = static_cast<quint32>(m_rtdb->roleEpoch());
    }
    snap.listenPortA = listenPortA();
    snap.listenPortB = listenPortB();
    for (QMap<qint64, PeerSession*>::const_iterator it = m_peers.constBegin();
         it != m_peers.constEnd(); ++it) {
        const PeerSession* peer = it.value();
        FepPeerStatus st;
        st.nodeAliaId = peer->nodeAliaId;
        st.nodeName = peer->info.nodeName;
        st.planeAUp = (peer->socketA != nullptr);
        st.planeBUp = (peer->socketB != nullptr);
        st.peerAddressA = peer->peerAddressA;
        st.peerAddressB = peer->peerAddressB;
        st.bundleId = peer->info.bundleId;
        st.bundleSha256 = peer->info.bundleSha256;
        st.dbConfigVersion = peer->info.dbConfigVersion;
        st.publishedAtUtc = peer->info.publishedAtUtc;
        st.publisher = peer->info.publisher;
        st.note = peer->info.note;
        st.portCount = peer->info.portCount;
        st.forwardCount = peer->info.forwardCount;
        st.ownedAnalogCount = peer->info.ownedAnalogCount;
        st.ownedDigitalCount = peer->info.ownedDigitalCount;
        st.ownedPowerCount = peer->info.ownedPowerCount;
        st.ownedTargetCount = static_cast<int>(peer->sortedTargets.size());
        st.lastRxUtcMs = peer->lastRxUtcMs;
        st.rxFrames = peer->rxFrames;
        st.txFrames = peer->txFrames;
        st.dedupDrops = peer->dedupDrops;
        snap.peers.append(st);
    }
    return snap;
}

void HubService::onNewConnectionA()
{
    acceptTcpClient(&m_serverA, 0);
}

void HubService::onNewConnectionB()
{
    acceptTcpClient(&m_serverB, 1);
}

void HubService::acceptTcpClient(QTcpServer* server, quint8 plane)
{
    static const int kMaxInboundConnections = 128;
    static const int kMaxUnauthedConnections = 32;
    while (server->hasPendingConnections()) {
        QTcpSocket* socket = server->nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        int unauthedCount = 0;
        for (QHash<QTcpSocket*, TcpConn*>::const_iterator it = m_tcpConns.constBegin();
             it != m_tcpConns.constEnd(); ++it) {
            if (it.value() != nullptr && it.value()->nodeAliaId <= 0) {
                ++unauthedCount;
            }
        }
        if (m_tcpConns.size() >= kMaxInboundConnections
            || unauthedCount >= kMaxUnauthedConnections) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
        socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        socket->setReadBufferSize(4 * 1024 * 1024);
        const qint64 monoNow = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
        TcpConn* conn = new TcpConn;
        conn->socket = socket;
        conn->plane = plane;
        conn->connectedMonoMs = monoNow;
        conn->lastRxMonoMs = monoNow;
        m_tcpConns.insert(socket, conn);
        connect(socket, &QTcpSocket::readyRead, this,
                [this, socket]() { onTcpReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this,
                [this, socket]() { onTcpDisconnected(socket); });
    }
}

void HubService::onTcpReadyRead(QTcpSocket* socket)
{
    static const int kMaxConnRxBufferBytes = 16 * 1024 * 1024;
    TcpConn* conn = m_tcpConns.value(socket, nullptr);
    if (conn == nullptr) {
        return;
    }
    conn->lastRxMonoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const QByteArray chunk = socket->readAll();
    if (chunk.size() > kMaxConnRxBufferBytes - conn->rxBuffer.size()) {
        conn->rxBuffer.clear();
        socket->abort();
        return;
    }
    conn->rxBuffer.append(chunk);
    QVector<WireFrame> frames;
    QString err;
    if (!extractFrames(&conn->rxBuffer, m_config.authSecret, &frames, &err)) {
        socket->abort();
        return;
    }
    for (int i = 0; i < frames.size(); ++i) {
        if (!m_tcpConns.contains(socket)) {
            return;
        }
        handleFrame(conn, frames.at(i));
    }
}

void HubService::onTcpDisconnected(QTcpSocket* socket)
{
    TcpConn* conn = m_tcpConns.take(socket);
    if (conn != nullptr) {
        if (conn->nodeAliaId > 0) {
            PeerSession* peer = m_peers.value(conn->nodeAliaId, nullptr);
            if (peer != nullptr) {
                if (peer->socketA == socket) {
                    peer->socketA = nullptr;
                    peer->peerAddressA.clear();
                }
                if (peer->socketB == socket) {
                    peer->socketB = nullptr;
                    peer->peerAddressB.clear();
                }
                if (peer->socketA == nullptr && peer->socketB == nullptr) {
                    const QList<quint64> opIds = m_pendingDeploys.keys();
                    for (int i = 0; i < opIds.size(); ++i) {
                        PendingDeploy* pd = m_pendingDeploys.value(opIds.at(i), nullptr);
                        if (pd != nullptr && pd->nodeAliaId == peer->nodeAliaId) {
                            HubDeployResult failed;
                            failed.ok = false;
                            failed.nodeAliaId = peer->nodeAliaId;
                            failed.error = QStringLiteral("前置节点 %1 在等待配置回执期间双网断线")
                                               .arg(peer->nodeAliaId);
                            finishPendingDeploy(pd->opId, failed);
                        }
                    }
                    invalidatePeerPoints(peer);
                }
            }
        }
        delete conn;
    }
    if (socket != nullptr) {
        socket->deleteLater();
    }
}

bool HubService::recordAndCheckDuplicate(PeerSession* peer, quint64 seq)
{
    if (seq == 0) {
        return false;
    }
    if (peer->seenSeqs.contains(seq)) {
        ++peer->dedupDrops;
        return true;
    }
    peer->seenSeqs.insert(seq);
    peer->seenOrder.push_back(seq);
    while (peer->seenOrder.size() > kMaxDedupWindow) {
        peer->seenSeqs.remove(peer->seenOrder.front());
        peer->seenOrder.pop_front();
    }
    return false;
}

void HubService::handleHello(TcpConn* conn, const WireFrame& frame)
{
    HelloInfo info;
    if (!decodeHello(frame.payload, &info) || info.nodeAliaId <= 0) {
        HelloAckInfo reject;
        reject.serverNodeName = m_config.serverNodeName;
        reject.accepted = false;
        reject.reason = QStringLiteral("无效的前置节点标识（nodeAliaId 必须大于 0）");
        WireFrame ackFrame;
        ackFrame.msgType = MsgHelloAck;
        ackFrame.plane = conn->plane;
        ackFrame.seq = 0;
        ackFrame.nodeAliaId = info.nodeAliaId;
        ackFrame.payload = encodeHelloAck(reject);
        sendFrameToSocket(conn->socket, ackFrame, nullptr);
        conn->socket->disconnectFromHost();
        return;
    }

    PeerSession* peer = m_peers.value(info.nodeAliaId, nullptr);
    const bool wasOffline =
        (peer == nullptr || (peer->socketA == nullptr && peer->socketB == nullptr));
    if (peer == nullptr) {
        peer = new PeerSession;
        peer->nodeAliaId = info.nodeAliaId;
        peer->nextTxSeq = (static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) << 20) | 1u;
        m_peers.insert(info.nodeAliaId, peer);
    }
    const bool bootChanged =
        (peer->bootNonce != 0 && info.bootNonce != 0 && info.bootNonce != peer->bootNonce);
    const bool bundleChanged =
        (!peer->info.bundleSha256.isEmpty() && info.bundleSha256 != peer->info.bundleSha256);
    if (wasOffline || bootChanged) {
        peer->seenSeqs.clear();
        peer->seenOrder.clear();
        peer->lastSentAutoReqSeq.clear();
        peer->needsAutoResync = true;
    } else if (bundleChanged) {
        peer->needsAutoResync = true;
    }

    const QString endpoint =
        front::formatPeerEndpoint(conn->socket->peerAddress(), conn->socket->peerPort());
    QTcpSocket* replacedSamePlane = nullptr;
    if (conn->plane == 0) {
        if (peer->socketA != nullptr && peer->socketA != conn->socket) {
            replacedSamePlane = peer->socketA;
        }
        peer->socketA = conn->socket;
        peer->peerAddressA = endpoint;
    } else {
        if (peer->socketB != nullptr && peer->socketB != conn->socket) {
            replacedSamePlane = peer->socketB;
        }
        peer->socketB = conn->socket;
        peer->peerAddressB = endpoint;
    }

    conn->nodeAliaId = info.nodeAliaId;
    conn->bootNonce = info.bootNonce;
    conn->helloDone = true;
    conn->lastRxMonoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (info.bootNonce != 0) {
        peer->bootNonce = info.bootNonce;
    }

    // 先挂上新连接再中止旧平面连接，避免同步触发 onTcpDisconnected 时误判双网全断而提前作废测点。
    if (replacedSamePlane != nullptr) {
        replacedSamePlane->abort();
    }
    if (bootChanged) {
        // 前置发生快速重启：立即清理另一平面上属于旧 bootNonce 的半开残留连接。
        if (conn->plane != 0 && peer->socketA != nullptr && peer->socketA != conn->socket) {
            const TcpConn* oldA = m_tcpConns.value(peer->socketA, nullptr);
            if (oldA == nullptr || oldA->bootNonce != info.bootNonce) {
                QTcpSocket* sockA = peer->socketA;
                peer->socketA = nullptr;
                peer->peerAddressA.clear();
                sockA->abort();
            }
        }
        if (conn->plane != 1 && peer->socketB != nullptr && peer->socketB != conn->socket) {
            const TcpConn* oldB = m_tcpConns.value(peer->socketB, nullptr);
            if (oldB == nullptr || oldB->bootNonce != info.bootNonce) {
                QTcpSocket* sockB = peer->socketB;
                peer->socketB = nullptr;
                peer->peerAddressB.clear();
                sockB->abort();
            }
        }
    }
    peer->info = info;
    peer->pointsInvalidated = false;
    peer->lastRxUtcMs = QDateTime::currentMSecsSinceEpoch();
    ++peer->rxFrames;

    const bool hasExplicitLists =
        !info.ownedAnalogIds.empty() || !info.ownedDigitalIds.empty() ||
        !info.ownedPowerIds.empty() ||
        (info.ownedAnalogCount == 0 && info.ownedDigitalCount == 0 && info.ownedPowerCount == 0);
    if (hasExplicitLists) {
        QSet<std::int64_t> nextAnalogs;
        for (std::size_t i = 0; i < info.ownedAnalogIds.size(); ++i) {
            nextAnalogs.insert(info.ownedAnalogIds[i]);
        }
        QSet<std::int64_t> nextDigitals;
        for (std::size_t i = 0; i < info.ownedDigitalIds.size(); ++i) {
            nextDigitals.insert(info.ownedDigitalIds[i]);
        }
        QSet<std::int64_t> nextPowers;
        for (std::size_t i = 0; i < info.ownedPowerIds.size(); ++i) {
            nextPowers.insert(info.ownedPowerIds[i]);
        }
        invalidateRemovedPoints(peer, nextAnalogs, nextDigitals, nextPowers);
        peer->ownedAnalogIds = nextAnalogs;
        peer->ownedDigitalIds = nextDigitals;
        peer->ownedPowerIds = nextPowers;
    }

    peer->sortedTargets = info.ownedTargets;
    std::sort(peer->sortedTargets.begin(), peer->sortedTargets.end(), targetKeyLess);
    peer->sortedTargets.erase(
        std::unique(peer->sortedTargets.begin(), peer->sortedTargets.end(), targetKeyEqual),
        peer->sortedTargets.end());
    QSet<TargetKeyPair> nextTargets;
    for (std::size_t i = 0; i < peer->sortedTargets.size(); ++i) {
        const TargetKeyPair pair(peer->sortedTargets[i].targetKind,
                                 peer->sortedTargets[i].targetId);
        nextTargets.insert(pair);
        if (!peer->targetSet.contains(pair)) {
            peer->needsAutoResync = true;
        }
    }
    peer->targetSet = nextTargets;

    HelloAckInfo ack;
    ack.serverNodeName = m_config.serverNodeName;
    ack.serverRole =
        (m_rtdb != nullptr && m_rtdb->isOpen()) ? m_rtdb->effectiveNodeRole() : rtdb::NodeRoleUnknown;
    ack.roleEpoch =
        (m_rtdb != nullptr && m_rtdb->isOpen()) ? static_cast<quint32>(m_rtdb->roleEpoch()) : 0u;
    ack.accepted = true;
    ack.serverBootNonce = m_serverBootNonce;

    WireFrame ackFrame;
    ackFrame.msgType = MsgHelloAck;
    ackFrame.plane = conn->plane;
    ackFrame.seq = ++peer->nextTxSeq;
    ackFrame.nodeAliaId = peer->nodeAliaId;
    ackFrame.payload = encodeHelloAck(ack);
    sendFrameToSocket(conn->socket, ackFrame, peer);
}

void HubService::handleFrame(TcpConn* conn, const WireFrame& frame)
{
    if (frame.msgType == MsgHello) {
        handleHello(conn, frame);
        return;
    }
    if (!conn->helloDone || conn->nodeAliaId <= 0) {
        conn->socket->abort();
        return;
    }
    PeerSession* peer = m_peers.value(conn->nodeAliaId, nullptr);
    if (peer == nullptr) {
        conn->socket->abort();
        return;
    }

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    peer->lastRxUtcMs = nowMs;
    ++peer->rxFrames;

    if (frame.msgType == MsgHeartbeat) {
        if (isServerActive() && m_rtdb != nullptr) {
            m_rtdb->beatData(nowMs);
        }
        return;
    }

    // 双网同序号帧去重：A/B 两网同时到达时只处理先到达的那一份。
    if (recordAndCheckDuplicate(peer, frame.seq)) {
        return;
    }

    if (frame.msgType == MsgDeployAck) {
        DeployAckInfo ack;
        if (decodeDeployAck(frame.payload, &ack)) {
            HubDeployResult res;
            res.ok = ack.ok;
            res.error = ack.error;
            res.nodeAliaId = peer->nodeAliaId;
            res.bundleId = ack.bundleId;
            res.bundleSha256 = ack.bundleSha256;
            res.dbConfigVersion = ack.dbConfigVersion;
            res.publishedAtUtc = ack.publishedAtUtc;
            if (res.ok) {
                peer->info.bundleId = ack.bundleId;
                peer->info.bundleSha256 = ack.bundleSha256;
                peer->info.dbConfigVersion = ack.dbConfigVersion;
                peer->info.publishedAtUtc = ack.publishedAtUtc;
            }
            finishPendingDeploy(ack.opId, res);
        }
        return;
    }

    if (!isServerActive() || m_rtdb == nullptr || !m_sink) {
        return;
    }

    switch (frame.msgType) {
    case MsgTelemetryBatch: {
        TelemetryBatch batch;
        if (decodeTelemetryBatch(frame.payload, &batch)) {
            peer->pointsInvalidated = false;
            if (!batch.analogs.empty()) {
                for (std::size_t i = 0; i < batch.analogs.size(); ++i) {
                    if (batch.analogs[i].YCSIGNALID > 0) {
                        peer->ownedAnalogIds.insert(batch.analogs[i].YCSIGNALID);
                    }
                }
                m_sink->writeAnalogBatch(batch.analogs);
            }
            if (!batch.digitals.empty()) {
                for (std::size_t i = 0; i < batch.digitals.size(); ++i) {
                    if (batch.digitals[i].YXSIGNALID > 0) {
                        peer->ownedDigitalIds.insert(batch.digitals[i].YXSIGNALID);
                    }
                }
                m_sink->writeDigitalBatch(batch.digitals);
            }
            if (!batch.powers.empty()) {
                for (std::size_t i = 0; i < batch.powers.size(); ++i) {
                    if (batch.powers[i].YMSIGNALID > 0) {
                        peer->ownedPowerIds.insert(batch.powers[i].YMSIGNALID);
                    }
                }
                m_sink->writePowerBatch(batch.powers);
            }
            if (!batch.soes.empty()) {
                for (std::size_t i = 0; i < batch.soes.size(); ++i) {
                    if (batch.soes[i].YXSIGNALID > 0) {
                        peer->ownedDigitalIds.insert(batch.soes[i].YXSIGNALID);
                    }
                }
                m_sink->writeSoeBatch(batch.soes);
            }
            m_rtdb->beatData(nowMs);
        }
        break;
    }
    case MsgCommandUp: {
        rtdb::CommandValue cmd;
        if (decodeCommandValue(frame.payload, &cmd)) {
            if (cmd.requestId != 0) {
                pruneCommandOrigins(nowMs);
                CommandOrigin origin;
                origin.nodeAliaId = peer->nodeAliaId;
                origin.utcMs = nowMs;
                m_commandOrigins.insert(cmd.requestId, origin);
            }
            m_rtdb->writeCommand(cmd);
        }
        break;
    }
    case MsgControlResultUp: {
        rtdb::ControlResult res;
        if (decodeControlResult(frame.payload, &res)) {
            m_rtdb->writeControlResult(res);
        }
        break;
    }
    case MsgAutoSetpointAckUp: {
        std::vector<AutoSetpointAckItem> acks;
        if (decodeAutoSetpointAcks(frame.payload, &acks)) {
            const std::int64_t serverMonoNow = rtdb::RtdbMng::monotonicNowMs();
            for (std::size_t i = 0; i < acks.size(); ++i) {
                const int slot =
                    m_rtdb->findAutoSetpointSlot(acks[i].targetKind, acks[i].targetId);
                if (slot >= 0) {
                    rtdb::AutoSetpointResponse resp = acks[i].response;
                    // 单调时钟不跨机直接复用，改以中心机收到回执时的本机单调时钟定标。
                    if (resp.ackMonoMs > 0) {
                        resp.ackMonoMs = serverMonoNow;
                    }
                    m_rtdb->ackAutoSetpointAt(slot, resp);
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

bool HubService::isSocketWritable(const QTcpSocket* socket) const
{
    return socket != nullptr && socket->state() == QAbstractSocket::ConnectedState &&
           socket->bytesToWrite() <= kMaxOutboundBytes;
}

bool HubService::isPeerWritable(const PeerSession* peer) const
{
    return peer != nullptr && (isSocketWritable(peer->socketA) || isSocketWritable(peer->socketB));
}

bool HubService::sendFrameToSocket(QTcpSocket* socket, const WireFrame& frame, PeerSession* peer)
{
    if (!isSocketWritable(socket)) {
        return false;
    }
    const QByteArray wire = encodeFrame(frame, m_config.authSecret);
    if (socket->write(wire) != wire.size()) {
        socket->abort();
        return false;
    }
    if (peer != nullptr) {
        ++peer->txFrames;
    }
    return true;
}

bool HubService::sendToPeer(PeerSession* peer, quint8 msgType, const QByteArray& payload)
{
    if (!isPeerWritable(peer)) {
        return false;
    }
    const quint64 seq = ++peer->nextTxSeq;
    bool sentAny = false;
    if (isSocketWritable(peer->socketA)) {
        WireFrame f;
        f.msgType = msgType;
        f.plane = 0;
        f.seq = seq;
        f.nodeAliaId = peer->nodeAliaId;
        f.payload = payload;
        if (sendFrameToSocket(peer->socketA, f, peer)) {
            sentAny = true;
        }
    }
    if (isSocketWritable(peer->socketB)) {
        WireFrame f;
        f.msgType = msgType;
        f.plane = 1;
        f.seq = seq;
        f.nodeAliaId = peer->nodeAliaId;
        f.payload = payload;
        if (sendFrameToSocket(peer->socketB, f, peer)) {
            sentAny = true;
        }
    }
    return sentAny;
}

bool HubService::isServerActive() const
{
    if (m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return false;
    }
    return m_rtdb->effectiveNodeRole() != rtdb::NodeRoleStandby;
}

void HubService::onPumpTick()
{
    if (!m_running || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    if (!isServerActive()) {
        return;
    }
    for (QMap<qint64, PeerSession*>::iterator it = m_peers.begin(); it != m_peers.end(); ++it) {
        PeerSession* peer = it.value();
        if (peer != nullptr && peer->socketA == nullptr && peer->socketB == nullptr
            && !peer->pointsInvalidated) {
            invalidatePeerPoints(peer);
        }
    }
    if (m_sink) {
        m_sink->flushPendingSoe();
    }
    pumpControlDown();
    pumpScadaResults();
    pumpAutoSetpoints();
}

void HubService::pumpControlDown()
{
    for (QMap<qint64, PeerSession*>::iterator it = m_peers.begin(); it != m_peers.end(); ++it) {
        PeerSession* peer = it.value();
        if (!isPeerWritable(peer) || peer->sortedTargets.empty()) {
            continue;
        }
        while (!peer->pendingControlDown.empty()) {
            const rtdb::CommandValue& pending = peer->pendingControlDown.front();
            if (!sendToPeer(peer, MsgControlDown, encodeCommandValue(pending))) {
                break;
            }
            peer->pendingControlDown.pop_front();
        }
        if (!peer->pendingControlDown.empty() || !isPeerWritable(peer)) {
            continue;
        }
        for (int n = 0; n < 64; ++n) {
            if (!isPeerWritable(peer)) {
                break;
            }
            rtdb::CommandValue cmd = rtdb::CommandValue::empty();
            if (!m_rtdb->popControlDownForTargets(peer->sortedTargets.data(),
                                                  peer->sortedTargets.size(), &cmd)) {
                break;
            }
            if (!sendToPeer(peer, MsgControlDown, encodeCommandValue(cmd))) {
                if (peer->pendingControlDown.size() < kMaxPendingControlDown) {
                    peer->pendingControlDown.push_back(cmd);
                }
                break;
            }
        }
    }
}

void HubService::pumpScadaResults()
{
    std::vector<rtdb::ControlResult> results;
    std::uint64_t lost = 0;
    const int n = m_rtdb->readControlResultSince(&m_scadaResultCursor, &results, 128, &lost);
    if (n <= 0) {
        return;
    }
    for (std::size_t i = 0; i < results.size(); ++i) {
        const rtdb::ControlResult& res = results[i];
        if (res.source != rtdb::ControlResultSourceScada || res.requestId == 0) {
            continue;
        }
        const QHash<qint64, CommandOrigin>::const_iterator originIt =
            m_commandOrigins.constFind(res.requestId);
        if (originIt == m_commandOrigins.constEnd()) {
            continue;
        }
        PeerSession* peer = m_peers.value(originIt.value().nodeAliaId, nullptr);
        if (peer != nullptr) {
            sendToPeer(peer, MsgControlResultDown, encodeControlResult(res));
        }
    }
}

void HubService::pumpAutoSetpoints()
{
    const std::uint32_t curSeq = m_rtdb->autoSetpointSeq();
    bool anyNeedsResync = false;
    for (QMap<qint64, PeerSession*>::const_iterator it = m_peers.constBegin();
         it != m_peers.constEnd(); ++it) {
        if (it.value()->needsAutoResync && isPeerWritable(it.value())) {
            anyNeedsResync = true;
            break;
        }
    }
    if (curSeq == m_lastAutoSeq && !anyNeedsResync) {
        return;
    }
    m_lastAutoSeq = curSeq;

    const int tableSize = m_rtdb->autoSetpointSlotTableSize();
    if (tableSize <= 0) {
        return;
    }

    QMap<qint64, std::vector<rtdb::AutoSetpointRequest> > perPeer;
    QMap<qint64, QVector<QPair<TargetKeyPair, quint64> > > perPeerCommits;
    const std::int64_t serverMonoNow = rtdb::RtdbMng::monotonicNowMs();

    for (int slot = 0; slot < tableSize; ++slot) {
        rtdb::AutoSetpointRequest req = rtdb::AutoSetpointRequest::empty();
        rtdb::AutoSetpointResponse resp = rtdb::AutoSetpointResponse::empty();
        if (!m_rtdb->readAutoSetpointAt(slot, &req, &resp)) {
            continue;
        }
        if (req.reqSeq == 0 || resp.ackReqSeq >= req.reqSeq) {
            continue;
        }
        const TargetKeyPair key(req.targetKind, req.targetId);
        for (QMap<qint64, PeerSession*>::iterator it = m_peers.begin(); it != m_peers.end(); ++it) {
            PeerSession* peer = it.value();
            if (!isPeerWritable(peer) || !peer->targetSet.contains(key)) {
                continue;
            }
            if (peer->lastSentAutoReqSeq.value(key, 0u) >= req.reqSeq) {
                continue;
            }
            rtdb::AutoSetpointRequest wireReq = req;
            if (wireReq.validUntilMonoMs > 0) {
                const std::int64_t remainMs = wireReq.validUntilMonoMs - serverMonoNow;
                if (remainMs <= 0) {
                    rtdb::AutoSetpointResponse expired = rtdb::AutoSetpointResponse::empty();
                    expired.ackReqSeq = req.reqSeq;
                    expired.state = rtdb::AutoExpired;
                    expired.resultCode = 2;
                    expired.ackMonoMs = serverMonoNow;
                    m_rtdb->ackAutoSetpointAt(slot, expired);
                    peer->lastSentAutoReqSeq.insert(key, req.reqSeq);
                    break;
                }
                // 跨机不传绝对单调时刻，改传正的剩余 TTL（毫秒），前置端收到后加回本机单调时钟。
                wireReq.validUntilMonoMs = remainMs;
            }
            perPeer[peer->nodeAliaId].push_back(wireReq);
            perPeerCommits[peer->nodeAliaId].append(qMakePair(key, static_cast<quint64>(req.reqSeq)));
            break;
        }
    }

    for (QMap<qint64, PeerSession*>::iterator it = m_peers.begin(); it != m_peers.end(); ++it) {
        PeerSession* peer = it.value();
        if (!isPeerWritable(peer)) {
            continue;
        }
        const std::vector<rtdb::AutoSetpointRequest>& batch = perPeer[peer->nodeAliaId];
        if (batch.empty()) {
            peer->needsAutoResync = false;
            continue;
        }
        if (sendToPeer(peer, MsgAutoSetpointDown, encodeAutoSetpoints(batch))) {
            const QVector<QPair<TargetKeyPair, quint64> >& commits =
                perPeerCommits[peer->nodeAliaId];
            for (int c = 0; c < commits.size(); ++c) {
                peer->lastSentAutoReqSeq.insert(commits.at(c).first, commits.at(c).second);
            }
            peer->needsAutoResync = false;
        } else {
            peer->needsAutoResync = true;
        }
    }
}

bool HubService::ownedByOtherOnlinePeer(const PeerSession* self, int kind, std::int64_t id) const
{
    for (QMap<qint64, PeerSession*>::const_iterator it = m_peers.constBegin();
         it != m_peers.constEnd(); ++it) {
        const PeerSession* other = it.value();
        if (other == nullptr || other == self ||
            (other->socketA == nullptr && other->socketB == nullptr)) {
            continue;
        }
        if (kind == 0 && other->ownedAnalogIds.contains(id)) {
            return true;
        }
        if (kind == 1 && other->ownedDigitalIds.contains(id)) {
            return true;
        }
        if (kind == 2 && other->ownedPowerIds.contains(id)) {
            return true;
        }
    }
    return false;
}

void HubService::invalidateRemovedPoints(const PeerSession* peer,
                                         const QSet<std::int64_t>& nextAnalogs,
                                         const QSet<std::int64_t>& nextDigitals,
                                         const QSet<std::int64_t>& nextPowers)
{
    if (peer == nullptr || peer->pointsInvalidated) {
        return;
    }
    if (!isServerActive() || m_rtdb == nullptr || !m_rtdb->isOpen() || !m_sink) {
        return;
    }
    std::vector<std::int64_t> removedAnalogs;
    for (QSet<std::int64_t>::const_iterator it = peer->ownedAnalogIds.constBegin();
         it != peer->ownedAnalogIds.constEnd(); ++it) {
        if (!nextAnalogs.contains(*it) && !ownedByOtherOnlinePeer(peer, 0, *it)) {
            removedAnalogs.push_back(*it);
        }
    }
    std::vector<std::int64_t> removedDigitals;
    for (QSet<std::int64_t>::const_iterator it = peer->ownedDigitalIds.constBegin();
         it != peer->ownedDigitalIds.constEnd(); ++it) {
        if (!nextDigitals.contains(*it) && !ownedByOtherOnlinePeer(peer, 1, *it)) {
            removedDigitals.push_back(*it);
        }
    }
    std::vector<std::int64_t> removedPowers;
    for (QSet<std::int64_t>::const_iterator it = peer->ownedPowerIds.constBegin();
         it != peer->ownedPowerIds.constEnd(); ++it) {
        if (!nextPowers.contains(*it) && !ownedByOtherOnlinePeer(peer, 2, *it)) {
            removedPowers.push_back(*it);
        }
    }
    if (!removedAnalogs.empty() || !removedDigitals.empty() || !removedPowers.empty()) {
        m_sink->markInvalidBatch(removedAnalogs, removedDigitals, removedPowers,
                                 QDateTime::currentMSecsSinceEpoch());
    }
}

void HubService::invalidatePeerPoints(PeerSession* peer)
{
    if (peer == nullptr || peer->pointsInvalidated) {
        return;
    }
    if (!isServerActive() || m_rtdb == nullptr || !m_rtdb->isOpen() || !m_sink) {
        return;
    }
    peer->pointsInvalidated = true;
    std::vector<std::int64_t> analogIds;
    analogIds.reserve(static_cast<std::size_t>(peer->ownedAnalogIds.size()));
    for (QSet<std::int64_t>::const_iterator it = peer->ownedAnalogIds.constBegin();
         it != peer->ownedAnalogIds.constEnd(); ++it) {
        analogIds.push_back(*it);
    }
    std::vector<std::int64_t> digitalIds;
    digitalIds.reserve(static_cast<std::size_t>(peer->ownedDigitalIds.size()));
    for (QSet<std::int64_t>::const_iterator it = peer->ownedDigitalIds.constBegin();
         it != peer->ownedDigitalIds.constEnd(); ++it) {
        digitalIds.push_back(*it);
    }
    std::vector<std::int64_t> powerIds;
    powerIds.reserve(static_cast<std::size_t>(peer->ownedPowerIds.size()));
    for (QSet<std::int64_t>::const_iterator it = peer->ownedPowerIds.constBegin();
         it != peer->ownedPowerIds.constEnd(); ++it) {
        powerIds.push_back(*it);
    }
    if (!analogIds.empty() || !digitalIds.empty() || !powerIds.empty()) {
        m_sink->markInvalidBatch(analogIds, digitalIds, powerIds,
                                 QDateTime::currentMSecsSinceEpoch());
    }
}

void HubService::pruneCommandOrigins(qint64 nowMs)
{
    if (m_commandOrigins.size() < kMaxCommandOrigins / 2) {
        return;
    }
    QHash<qint64, CommandOrigin>::iterator it = m_commandOrigins.begin();
    while (it != m_commandOrigins.end()) {
        if (nowMs - it.value().utcMs > kCommandOriginTtlMs) {
            it = m_commandOrigins.erase(it);
        } else {
            ++it;
        }
    }
}

void HubService::onHeartbeatTick()
{
    if (!m_running || m_rtdb == nullptr || !m_rtdb->isOpen()) {
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const int hbMs = m_config.heartbeatIntervalMs > 0 ? m_config.heartbeatIntervalMs
                                                      : kDefaultHeartbeatMs;
    const qint64 helloTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 3000);
    const qint64 peerTimeoutMs = qMax<qint64>(static_cast<qint64>(hbMs) * 6, 1500);
    QVector<QTcpSocket*> staleSockets;
    for (QHash<QTcpSocket*, TcpConn*>::const_iterator it = m_tcpConns.constBegin();
         it != m_tcpConns.constEnd(); ++it) {
        TcpConn* conn = it.value();
        if (conn == nullptr || conn->socket == nullptr) {
            continue;
        }
        if (!conn->helloDone && nowMono - conn->connectedMonoMs > helloTimeoutMs) {
            staleSockets.append(conn->socket);
        } else if (conn->helloDone && nowMono - conn->lastRxMonoMs > peerTimeoutMs) {
            staleSockets.append(conn->socket);
        }
    }
    for (int i = 0; i < staleSockets.size(); ++i) {
        if (m_tcpConns.contains(staleSockets.at(i))) {
            staleSockets.at(i)->abort();
        }
    }

    HeartbeatInfo hb;
    hb.utcMs = QDateTime::currentMSecsSinceEpoch();
    hb.role = m_rtdb->effectiveNodeRole();
    hb.roleEpoch = static_cast<quint32>(m_rtdb->roleEpoch());
    hb.dataBeatMs = m_rtdb->dataBeatMs();
    const QByteArray payload = encodeHeartbeat(hb);

    for (QMap<qint64, PeerSession*>::iterator it = m_peers.begin(); it != m_peers.end(); ++it) {
        PeerSession* peer = it.value();
        if (peer->socketA != nullptr || peer->socketB != nullptr) {
            sendToPeer(peer, MsgHeartbeat, payload);
        }
    }
}

void HubService::onNewControlConnection()
{
    while (m_controlServer.hasPendingConnections()) {
        QLocalSocket* socket = m_controlServer.nextPendingConnection();
        if (socket == nullptr) {
            continue;
        }
        ControlConn* conn = new ControlConn;
        conn->socket = socket;
        m_controlConns.insert(socket, conn);
        connect(socket, &QLocalSocket::readyRead, this,
                [this, socket]() { onControlReadyRead(socket); });
        connect(socket, &QLocalSocket::disconnected, this,
                [this, socket]() { onControlDisconnected(socket); });
    }
}

void HubService::onControlReadyRead(QLocalSocket* socket)
{
    ControlConn* conn = m_controlConns.value(socket, nullptr);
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
        handleControlPacket(socket, packets.at(i));
    }
}

void HubService::onControlDisconnected(QLocalSocket* socket)
{
    ControlConn* conn = m_controlConns.take(socket);
    delete conn;
    if (socket != nullptr) {
        socket->deleteLater();
    }
}

void HubService::handleControlPacket(QLocalSocket* socket, const QJsonObject& req)
{
    const QString op = req.value(QStringLiteral("op")).toString();
    if (op == QStringLiteral("status")) {
        socket->write(encodeLocalPacket(statusToJson(statusSnapshot())));
        socket->flush();
        return;
    }

    if (op == QStringLiteral("push") || op == QStringLiteral("rollback")) {
        const qint64 nodeAliaId =
            static_cast<qint64>(req.value(QStringLiteral("nodeAliaId")).toDouble(0.0));
        PeerSession* peer = m_peers.value(nodeAliaId, nullptr);
        if (peer == nullptr || (peer->socketA == nullptr && peer->socketB == nullptr)) {
            HubDeployResult fail;
            fail.ok = false;
            fail.nodeAliaId = nodeAliaId;
            fail.error = QStringLiteral("前置节点 %1 当前不在线，无法下发或回滚").arg(nodeAliaId);
            socket->write(encodeLocalPacket(deployResultToJson(fail)));
            socket->flush();
            return;
        }

        QByteArray rawBundle;
        if (op == QStringLiteral("push")) {
            rawBundle = QByteArray::fromBase64(
                req.value(QStringLiteral("bundleBase64")).toString().toLatin1());
            front::FepBundle probe;
            QString decodeErr;
            if (!front::FepBundle::decode(rawBundle, &probe, &decodeErr)) {
                HubDeployResult fail;
                fail.ok = false;
                fail.nodeAliaId = nodeAliaId;
                fail.error = QStringLiteral("待下发配置包校验未通过：%1").arg(decodeErr);
                socket->write(encodeLocalPacket(deployResultToJson(fail)));
                socket->flush();
                return;
            }
            if (probe.meta.nodeAliaId > 0 && probe.meta.nodeAliaId != nodeAliaId) {
                HubDeployResult fail;
                fail.ok = false;
                fail.nodeAliaId = nodeAliaId;
                fail.error = QStringLiteral("配置包目标节点 %1 与下发目标节点 %2 不一致")
                                 .arg(probe.meta.nodeAliaId)
                                 .arg(nodeAliaId);
                socket->write(encodeLocalPacket(deployResultToJson(fail)));
                socket->flush();
                return;
            }
        }

        const quint64 opId = m_nextDeployOpId++;
        PendingDeploy* pd = new PendingDeploy;
        pd->opId = opId;
        pd->nodeAliaId = nodeAliaId;
        pd->clientSocket = socket;
        pd->timeoutTimer = new QTimer(this);
        pd->timeoutTimer->setSingleShot(true);
        connect(pd->timeoutTimer, &QTimer::timeout, this, [this, opId, nodeAliaId]() {
            HubDeployResult timeoutRes;
            timeoutRes.ok = false;
            timeoutRes.nodeAliaId = nodeAliaId;
            timeoutRes.error = QStringLiteral("等待前置节点 %1 配置应用回执超时").arg(nodeAliaId);
            finishPendingDeploy(opId, timeoutRes);
        });
        m_pendingDeploys.insert(opId, pd);
        pd->timeoutTimer->start(m_config.deployTimeoutMs > 0 ? m_config.deployTimeoutMs : 12000);

        const bool sent = (op == QStringLiteral("push"))
                              ? sendToPeer(peer, MsgDeployBundle, encodeDeployBundle(opId, rawBundle))
                              : sendToPeer(peer, MsgRollbackBundle, encodeRollbackBundle(opId));
        if (!sent) {
            HubDeployResult fail;
            fail.ok = false;
            fail.nodeAliaId = nodeAliaId;
            fail.error = QStringLiteral("发送配置管理帧到前置节点 %1 失败").arg(nodeAliaId);
            finishPendingDeploy(opId, fail);
        }
        return;
    }

    QJsonObject fail;
    fail.insert(QStringLiteral("ok"), false);
    fail.insert(QStringLiteral("error"), QStringLiteral("未知管理命令：%1").arg(op));
    socket->write(encodeLocalPacket(fail));
    socket->flush();
}

void HubService::finishPendingDeploy(quint64 opId, const HubDeployResult& result)
{
    PendingDeploy* pd = m_pendingDeploys.take(opId);
    if (pd == nullptr) {
        return;
    }
    if (pd->timeoutTimer != nullptr) {
        pd->timeoutTimer->stop();
        pd->timeoutTimer->deleteLater();
    }
    if (pd->clientSocket != nullptr &&
        pd->clientSocket->state() == QLocalSocket::ConnectedState) {
        pd->clientSocket->write(encodeLocalPacket(deployResultToJson(result)));
        pd->clientSocket->flush();
    }
    delete pd;
}

}  // namespace fep
}  // namespace arp
