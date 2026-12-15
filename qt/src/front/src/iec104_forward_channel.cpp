#include "arp/front/iec104_forward_channel.h"

#include "arp/front/control_audit_log.h"
#include "arp/front/dispatch_convention.h"
#include "arp/front/front_log.h"
#include "arp/scada/records.h"
#include "arp/wf/checker.h"
#include "arp/wf/control_sink.h"
#include "arp/wf/wf_convention.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QPointer>
#include <QtNetwork/QHostAddress>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QTcpSocket>

#include <cmath>
#include <vector>

namespace arp {
namespace front {

namespace {

// 断面变化检查的周期（毫秒）。
const int kScanMs = 100;
// 每次扫描最多读的 SOE 条数。
const int kSoeBatch = 256;
// 子站的规约名字，与主站侧一致，只用于会话内部标识。
const int kIec104ProtocolId = 104;
// 站召唤的询问标识。
const quint8 kStationQoi = 20;
// 正向隔离发送方断开或连不上后的重连间隔（毫秒）。
const int kReconnectMs = 1000;
// 每次扫描最多读的遥控结论条数。
const int kResultBatch = 64;
// 调度转发允许的最大并发主站连接数与单连接待写缓冲上限（1 MiB），防止慢连接或洪泛耗尽内存。
const int kMaxForwardConnections = 16;
const qint64 kMaxPendingWriteBytes = 1024 * 1024;
// 带时标遥控/设点命令允许的最大时钟偏差（毫秒），超出则拒绝执行。
const qint64 kMaxCommandTimeSkewMs = 60000;

qint64 forwardNowMonoMs()
{
    return static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
}

// 遥信值到 104 转发单点映射：仅 0 为分、1 为合；双点中间态(2)/坏态(3)或异常值严禁误报为有效合位，一律置 IV。
void fillForwardDigitalPoint(double rawValue, quint8 quality, protocol::Iec104SlavePoint* point)
{
    point->kind = protocol::Iec104PointSingle;
    const int iv = qRound(rawValue);
    const bool validPos = (iv == 0 || iv == 1);
    point->on = (iv == 1);
    point->invalid = !validPos || ((quality & kForwardQualityInvalid) != 0);
    point->quality = quality & static_cast<quint8>(~kForwardQualityInvalid);
}

}  // namespace

Iec104ForwardChannel::Iec104ForwardChannel(const PortConfig& config, rtdb::RtdbMng* db,
                                           QObject* parent)
    : QObject(parent),
      m_config(config),
      m_db(db),
      m_server(),
      m_scanTimer(),
      m_links(),
      m_states(),
      m_soeIndex(),
      m_controlIndex(),
      m_pointIdIndex(),
      m_batchSlots(),
      m_ycIds(),
      m_yxIds(),
      m_ymIds(),
      m_ycSnap(),
      m_ycFound(),
      m_yxSnap(),
      m_yxFound(),
      m_ymSnap(),
      m_ymFound(),
      m_sessionPort(),
      m_soeCursor(),
      m_pending(),
      m_wfChecker(nullptr),
      m_wfView(nullptr),
      m_operatorName(),
      m_sourceName(),
      m_resultCursor(),
      m_connecting(0),
      m_reconnectTimer(),
      m_nextPushMs(0),
      m_lastLinkState(protocol::LinkStateDown),
      m_auditLog(nullptr)
{
    m_server.setProxy(QNetworkProxy::NoProxy);
    m_scanTimer.setInterval(kScanMs);
    connect(&m_scanTimer, SIGNAL(timeout()), this, SLOT(onScanTimer()));
    connect(&m_server, SIGNAL(newConnection()), this, SLOT(onNewConnection()));
    m_reconnectTimer.setSingleShot(true);
    connect(&m_reconnectTimer, SIGNAL(timeout()), this, SLOT(onReconnectTimer()));
    const QString name =
        m_config.channelName.isEmpty()
            ? tr("调度通道 %1").arg(static_cast<qlonglong>(m_config.hostId))
            : m_config.channelName;
    m_sourceName = name;
    m_operatorName = tr("调度：%1").arg(name);
}

Iec104ForwardChannel::~Iec104ForwardChannel()
{
    stop();
}

bool Iec104ForwardChannel::start(QString* error)
{
    if (m_server.isListening() || m_scanTimer.isActive()) {
        return true;
    }
    if (m_db == 0) {
        if (error != nullptr) {
            *error = QStringLiteral("调度转发没有实时库句柄");
        }
        return false;
    }
    m_sessionPort = m_config.port;
    if (!forwardSender()) {
        const int port = m_config.port.net.PARANETPORT;
        if (!m_server.listen(QHostAddress::Any, static_cast<quint16>(port))) {
            if (error != nullptr) {
                *error = QStringLiteral("调度转发监听端口 %1 失败：%2")
                             .arg(port)
                             .arg(m_server.errorString());
            }
            return false;
        }
        m_sessionPort.net.PARANETPORT = m_server.serverPort();
    }
    m_states.clear();
    for (int i = 0; i < m_config.points.size(); ++i) {
        PointState state;
        state.known = false;
        state.value = 0.0;
        state.engValue = 0.0;
        state.quality = 0;
        m_states.append(state);
    }
    buildIndexes();
    seedInitialStates();
    warnDuplicateAddresses();
    m_soeCursor = m_db->cursorAtEnd(rtdb::kQueueSoe);
    m_resultCursor = m_db->cursorAtEnd(rtdb::kQueueControlResult);
    m_scanTimer.start();
    if (forwardSender()) {
        onReconnectTimer();
    }
    updateLinkState();
    return true;
}

void Iec104ForwardChannel::stop()
{
    m_scanTimer.stop();
    m_reconnectTimer.stop();
    delete m_connecting;
    m_connecting = 0;
    for (int i = 0; i < m_links.size(); ++i) {
        delete m_links.at(i).session;
        delete m_links.at(i).socket;
    }
    m_links.clear();
    m_pending.clear();
    m_server.close();
    updateLinkState();
}

void Iec104ForwardChannel::setWf(wf::Checker* checker, const wf::StateView* view)
{
    m_wfChecker = checker;
    m_wfView = view;
}

void Iec104ForwardChannel::setAuditLog(ControlAuditLog* log)
{
    m_auditLog = log;
}

void Iec104ForwardChannel::recordDispatchAudit(const QString& event, QTcpSocket* socket,
                                               const protocol::Iec104SlaveCommand* command,
                                               const rtdb::CommandValue* value, int resultCode,
                                               const QString& note) const
{
    if (m_auditLog == nullptr || !m_auditLog->isEnabled()) {
        return;
    }
    ControlAuditRecord rec;
    rec.utcMs = QDateTime::currentMSecsSinceEpoch();
    rec.monoMs = forwardNowMonoMs();
    rec.event = event;
    rec.lane = QStringLiteral("dispatch");
    rec.portId = m_config.port.PORTID;
    rec.channelId = m_config.hostId;
    rec.sourceName = m_sourceName;
    rec.resultCode = resultCode;
    rec.note = note;
    if (socket != nullptr) {
        rec.peerEndpoint = formatPeerEndpoint(socket->peerAddress(), socket->peerPort());
    }
    if (command != nullptr) {
        rec.originator = static_cast<int>(command->originator);
        rec.rawFrame = command->asdu;
    }
    if (value != nullptr) {
        rec.requestId = value->requestId;
        rec.targetKind = static_cast<int>(value->targetKind);
        rec.signalId = value->CTRLSIGNALID;
        rec.controlType = static_cast<int>(value->CONTROLTYPE);
        rec.operType = static_cast<int>(value->OPERTYPE);
        rec.controlStep = static_cast<int>(value->controlStep);
        rec.value = value->SETTINGVALUE;
    }
    m_auditLog->record(rec);
}

QString Iec104ForwardChannel::operatorName() const
{
    return m_operatorName;
}

QString Iec104ForwardChannel::sourceName() const
{
    return m_sourceName;
}

quint16 Iec104ForwardChannel::listenPort() const
{
    return m_server.serverPort();
}

int Iec104ForwardChannel::connectionCount() const
{
    return m_links.size();
}

int Iec104ForwardChannel::linkState() const
{
    return m_lastLinkState;
}

const PortConfig& Iec104ForwardChannel::config() const
{
    return m_config;
}

// 不同类型的点用了同一个信息体地址时，主站按地址区分不了，读命令也只回第一个。只写日志，照常转发。
void Iec104ForwardChannel::warnDuplicateAddresses() const
{
    QHash<int, int> seen;
    for (int i = 0; i < m_config.points.size(); ++i) {
        const int pointId = m_config.points.at(i).pointId;
        if (seen.contains(pointId)) {
            logError(QStringLiteral("调度转发 %1：信息体地址 %2 有多个点在用，主站区分不了")
                         .arg(static_cast<qlonglong>(m_config.hostId))
                         .arg(pointId));
        }
        seen.insert(pointId, i);
    }
}

bool Iec104ForwardChannel::peerAllowed(const QHostAddress& peer) const
{
    if (m_config.allowedMasterIps.isEmpty()) {
        return !m_config.restrictMasterIps;
    }
    bool v4Ok = false;
    const quint32 v4 = peer.toIPv4Address(&v4Ok);
    const QHostAddress normalized = v4Ok ? QHostAddress(v4) : peer;
    for (int i = 0; i < m_config.allowedMasterIps.size(); ++i) {
        QHostAddress allowed;
        if (allowed.setAddress(m_config.allowedMasterIps.at(i)) && allowed == normalized) {
            return true;
        }
    }
    return false;
}

bool Iec104ForwardChannel::controlEnabledByYx(QString* reason) const
{
    if (m_config.controlEnableYxId <= 0) {
        return true;
    }
    rtdb::DigitalValue digital = rtdb::DigitalValue();
    if (!m_db->readYx(m_config.controlEnableYxId, &digital)) {
        if (reason != nullptr) {
            *reason = QStringLiteral("遥控投入遥信 %1 不在实时库断面中")
                          .arg(static_cast<qlonglong>(m_config.controlEnableYxId));
        }
        return false;
    }
    if ((digital.STATUS & kForwardQualityInvalid) != 0) {
        if (reason != nullptr) {
            *reason = QStringLiteral("遥控投入遥信 %1 品质无效")
                          .arg(static_cast<qlonglong>(m_config.controlEnableYxId));
        }
        return false;
    }
    if (static_cast<int>(digital.REALVALUE) != m_config.controlEnableYxState) {
        if (reason != nullptr) {
            *reason = QStringLiteral("遥控投入遥信 %1 当前值 %2 不满足允许值 %3")
                          .arg(static_cast<qlonglong>(m_config.controlEnableYxId))
                          .arg(static_cast<int>(digital.REALVALUE))
                          .arg(m_config.controlEnableYxState);
        }
        return false;
    }
    return true;
}

int Iec104ForwardChannel::indexOfSocket(QObject* socket) const
{
    for (int i = 0; i < m_links.size(); ++i) {
        if (m_links.at(i).socket == socket) {
            return i;
        }
    }
    return -1;
}

QVector<QPointer<QTcpSocket> > Iec104ForwardChannel::snapshotSockets() const
{
    QVector<QPointer<QTcpSocket> > sockets;
    sockets.reserve(m_links.size());
    for (int i = 0; i < m_links.size(); ++i) {
        sockets.append(QPointer<QTcpSocket>(m_links.at(i).socket));
    }
    return sockets;
}

bool Iec104ForwardChannel::hasStartedLink() const
{
    for (int i = 0; i < m_links.size(); ++i) {
        if (m_links.at(i).session != nullptr && m_links.at(i).session->started()) {
            return true;
        }
    }
    return false;
}

void Iec104ForwardChannel::updateLinkState()
{
    int next = protocol::LinkStateDown;
    if (hasStartedLink()) {
        next = protocol::LinkStateUp;
    } else if (!m_links.isEmpty() || m_connecting != nullptr) {
        next = protocol::LinkStateOpening;
    }
    if (next == m_lastLinkState) {
        return;
    }
    m_lastLinkState = next;
    emit linkStateChanged(next);
}

void Iec104ForwardChannel::seedInitialStates()
{
    refreshSnapshot(true, false);
    for (int i = 0; i < m_config.points.size(); ++i) {
        if (m_config.points.at(i).role == protocol::RolePower) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        double engValue = 0.0;
        qint64 rawStatus = 0;
        if (decodePointFromSnapshot(i, &point, &engValue, &rawStatus)) {
            m_states[i] = stateOf(point, engValue, rawStatus);
        }
    }
}

void Iec104ForwardChannel::buildIndexes()
{
    m_soeIndex.clear();
    m_controlIndex.clear();
    m_pointIdIndex.clear();
    m_batchSlots.clear();
    m_ycIds.clear();
    m_yxIds.clear();
    m_ymIds.clear();
    m_batchSlots.resize(m_config.points.size());
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& binding = m_config.points.at(i);
        if (!m_pointIdIndex.contains(binding.pointId)) {
            m_pointIdIndex.insert(binding.pointId, i);
        }
        if (binding.soeTransfer && binding.role == protocol::RoleDigital
            && !m_soeIndex.contains(binding.signalId)) {
            m_soeIndex.insert(binding.signalId, i);
        }
        if (binding.role == protocol::RoleAnalog) {
            m_batchSlots[i] = static_cast<int>(m_ycIds.size());
            m_ycIds.push_back(binding.signalId);
        } else if (binding.role == protocol::RoleDigital) {
            m_batchSlots[i] = static_cast<int>(m_yxIds.size());
            m_yxIds.push_back(binding.signalId);
        } else if (binding.role == protocol::RolePower) {
            m_batchSlots[i] = static_cast<int>(m_ymIds.size());
            m_ymIds.push_back(binding.signalId);
        } else {
            m_batchSlots[i] = -1;
        }
    }
    for (int i = 0; i < m_config.controls.size(); ++i) {
        const int ptId = m_config.controls.at(i).pointId;
        if (!m_controlIndex.contains(ptId)) {
            m_controlIndex.insert(ptId, i);
        }
    }
}

void Iec104ForwardChannel::refreshSnapshot(bool includeMonitor, bool includePower)
{
    if (m_db == nullptr) {
        return;
    }
    if (includeMonitor) {
        if (!m_ycIds.empty()) {
            m_db->readYcBatch(m_ycIds, &m_ycSnap, &m_ycFound);
        }
        if (!m_yxIds.empty()) {
            m_db->readYxBatch(m_yxIds, &m_yxSnap, &m_yxFound);
        }
    }
    if (includePower && !m_ymIds.empty()) {
        m_db->readPowerBatch(m_ymIds, &m_ymSnap, &m_ymFound);
    }
}

void Iec104ForwardChannel::formatDigitalPoint(const PointBinding& binding,
                                              const rtdb::DigitalValue& digital,
                                              protocol::Iec104SlavePoint* point,
                                              double* engValue) const
{
    point->pointId = static_cast<quint32>(binding.pointId);
    const quint8 quality = dispatchQualityOf(digital.STATUS, m_config.forwardSubstituted);
    fillForwardDigitalPoint(digital.REALVALUE, quality, point);
    if (engValue != nullptr) {
        *engValue = digital.REALVALUE;
    }
}

void Iec104ForwardChannel::formatAnalogPoint(const PointBinding& binding,
                                             const rtdb::AnalogValue& analog,
                                             protocol::Iec104SlavePoint* point,
                                             double* engValue) const
{
    point->pointId = static_cast<quint32>(binding.pointId);
    const quint8 quality = dispatchQualityOf(analog.STATUS, m_config.forwardSubstituted);
    point->invalid = (quality & kForwardQualityInvalid) != 0;
    point->quality = quality & static_cast<quint8>(~kForwardQualityInvalid);
    if (engValue != nullptr) {
        *engValue = analog.REALVALUE;
    }
    encodeAnalog(binding, analog.REALVALUE, point);
}

void Iec104ForwardChannel::formatPowerPoint(const PointBinding& binding,
                                            const rtdb::PowerValue& power,
                                            protocol::Iec104SlavePoint* point,
                                            double* engValue) const
{
    point->pointId = static_cast<quint32>(binding.pointId);
    // BCR 没有 SB、BL 位，STATUS 的 0x20 在遥脉上是置数而不是进位（CY），只转出 IV。
    point->kind = protocol::Iec104PointIntegrated;
    if (!std::isfinite(power.REALVALUE) || power.REALVALUE < -2147483648.0
        || power.REALVALUE > 2147483647.0) {
        point->counter = power.REALVALUE > 0.0 ? 2147483647
                                               : (power.REALVALUE < 0.0 ? (-2147483647 - 1) : 0);
        point->invalid = true;
    } else {
        point->counter = static_cast<qint32>(std::llround(power.REALVALUE));
        point->invalid = (power.STATUS & kForwardQualityInvalid) != 0;
    }
    point->quality = 0;
    if (engValue != nullptr) {
        *engValue = power.REALVALUE;
    }
}

bool Iec104ForwardChannel::decodePointFromSnapshot(int pointIndex,
                                                   protocol::Iec104SlavePoint* point,
                                                   double* engValue, qint64* rawStatus) const
{
    if (engValue != nullptr) {
        *engValue = 0.0;
    }
    if (rawStatus != nullptr) {
        *rawStatus = 0;
    }
    if (pointIndex < 0 || pointIndex >= m_config.points.size()
        || pointIndex >= m_batchSlots.size()) {
        return false;
    }
    const PointBinding& binding = m_config.points.at(pointIndex);
    const int slot = m_batchSlots.at(pointIndex);
    if (slot < 0) {
        return false;
    }
    const std::size_t idx = static_cast<std::size_t>(slot);
    if (binding.role == protocol::RoleDigital) {
        if (idx >= m_yxFound.size() || !m_yxFound[idx]) {
            return false;
        }
        if (rawStatus != nullptr) {
            *rawStatus = m_yxSnap[idx].STATUS;
        }
        formatDigitalPoint(binding, m_yxSnap[idx], point, engValue);
        return true;
    }
    if (binding.role == protocol::RoleAnalog) {
        if (idx >= m_ycFound.size() || !m_ycFound[idx]) {
            return false;
        }
        if (rawStatus != nullptr) {
            *rawStatus = m_ycSnap[idx].STATUS;
        }
        formatAnalogPoint(binding, m_ycSnap[idx], point, engValue);
        return true;
    }
    if (binding.role == protocol::RolePower) {
        if (idx >= m_ymFound.size() || !m_ymFound[idx]) {
            return false;
        }
        if (rawStatus != nullptr) {
            *rawStatus = m_ymSnap[idx].STATUS;
        }
        formatPowerPoint(binding, m_ymSnap[idx], point, engValue);
        return true;
    }
    return false;
}

bool Iec104ForwardChannel::forwardSender() const
{
    return m_config.iec104.isolation == Isolation::Forward;
}

void Iec104ForwardChannel::onNewConnection()
{
    while (m_server.hasPendingConnections()) {
        QTcpSocket* socket = m_server.nextPendingConnection();
        if (!peerAllowed(socket->peerAddress())) {
            recordDispatchAudit(QStringLiteral("dispatch_reject_peer"), socket, nullptr, nullptr,
                                scada::control_result::Rejected, QStringLiteral("不在主站白名单内"));
            logError(QStringLiteral("调度转发 %1 拒绝不在主站白名单内的连接：%2")
                         .arg(static_cast<qlonglong>(m_config.hostId))
                         .arg(socket->peerAddress().toString()));
            socket->abort();
            socket->deleteLater();
            continue;
        }
        if (m_links.size() >= kMaxForwardConnections) {
            logError(QStringLiteral("调度转发连接数已达上限 %1，拒绝来自 %2 的新连接")
                         .arg(kMaxForwardConnections)
                         .arg(socket->peerAddress().toString()));
            socket->abort();
            socket->deleteLater();
            continue;
        }
        socket->setParent(this);
        addLink(socket);
    }
}

void Iec104ForwardChannel::onReconnectTimer()
{
    if (!m_scanTimer.isActive() || m_connecting != 0 || !m_links.isEmpty()) {
        return;
    }
    m_connecting = new QTcpSocket(this);
    m_connecting->setProxy(QNetworkProxy::NoProxy);
    connect(m_connecting, SIGNAL(connected()), this, SLOT(onClientConnected()));
    connect(m_connecting, SIGNAL(error(QAbstractSocket::SocketError)), this, SLOT(onClientError()));
    m_connecting->connectToHost(m_config.port.net.PARANETADDR,
                                static_cast<quint16>(m_config.port.net.PARANETPORT));
}

void Iec104ForwardChannel::onClientConnected()
{
    QTcpSocket* socket = m_connecting;
    m_connecting = 0;
    if (socket == 0) {
        return;
    }
    socket->disconnect(this);
    addLink(socket);
    logInfo(QStringLiteral("调度转发（正向隔离）已连上 %1:%2，开始上送")
                .arg(m_config.port.net.PARANETADDR)
                .arg(m_config.port.net.PARANETPORT));
    pushRound(forwardNowMonoMs());
}

void Iec104ForwardChannel::onClientError()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    if (socket == 0 || socket != m_connecting) {
        return;
    }
    m_connecting = 0;
    socket->disconnect(this);
    socket->deleteLater();
    scheduleReconnect();
}

void Iec104ForwardChannel::scheduleReconnect()
{
    if (forwardSender() && m_scanTimer.isActive() && !m_reconnectTimer.isActive()) {
        m_reconnectTimer.start(kReconnectMs);
    }
}

// 正向隔离：主动送一轮全数据，等同于应答一次站召唤。
void Iec104ForwardChannel::pushRound(qint64 now)
{
    const QVector<QPointer<QTcpSocket> > sockets = snapshotSockets();
    for (int s = 0; s < sockets.size(); ++s) {
        const int l = indexOfSocket(sockets.at(s).data());
        if (l >= 0) {
            answerStationInterrogation(l);
        }
    }
    const qint64 periodMs = static_cast<qint64>(iec104GiPeriodSec(m_config.iec104, true)) * 1000;
    m_nextPushMs = periodMs > 0 ? now + periodMs : 0;
}

void Iec104ForwardChannel::addLink(QTcpSocket* socket)
{
    socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    socket->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    socket->setReadBufferSize(512 * 1024);
    protocol::ProtocolName name;
    name.protocolId = kIec104ProtocolId;
    name.protocolName = QString::fromLatin1("IEC 60870-5-104");
    name.realProtocolId = QString::fromLatin1("IEC104");
    name.tagInfo = QString::fromLatin1("104");
    // 会话只看端口参数判断传输是否可用（端口打开、地址和端口号有效）。这条连接已经连上，
    // 按连接本身填：库里子站端口的 PARANETADDR 常常是空的，IFOPENED 也可能没填。
    protocol::CommPortLink port = m_sessionPort;
    port.IFOPENED = 1;
    port.net.useBackup = false;
    port.net.PARANETADDR = socket->peerAddress().toString();
    port.net.PARANETPORT = socket->peerPort();
    Link link;
    link.socket = socket;
    link.session = new protocol::Iec104SlaveSession(name, port,
                                                    static_cast<quint16>(m_config.commonAddress));
    link.session->setTimeoutConfig(m_config.timeout);
    link.session->setTimeSpec(m_config.iec104.cp56Local ? Qt::LocalTime : Qt::UTC);
    if (forwardSender()) {
        link.session->setDirection(protocol::Iec104SendOnly);
    }
    m_links.append(link);
    connect(socket, SIGNAL(readyRead()), this, SLOT(onSocketReadyRead()));
    connect(socket, SIGNAL(disconnected()), this, SLOT(onSocketDisconnected()));
    updateLinkState();
}

void Iec104ForwardChannel::onSocketReadyRead()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    int index = indexOfSocket(socket);
    if (index < 0) {
        return;
    }
    QPointer<QTcpSocket> guard(socket);
    const qint64 now = forwardNowMonoMs();
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    const QByteArray incoming = socket->readAll();
    if (!incoming.isEmpty()) {
        const QString peer = formatPeerEndpoint(socket->peerAddress(), socket->peerPort());
        emit trafficObserved(false, protocol::NetSideA, incoming);
        emit peerTrafficObserved(false, protocol::NetSideA, incoming, peer);
    }
    QVector<QByteArray> frames;
    const protocol::SessionError fed =
        session->feed(incoming, now, protocol::NetSideA, &frames);
    updateLinkState();
    writeFrames(socket, frames);
    // writeFrames 积压超限时可能同步触发 abort() -> onSocketDisconnected() 释放 session。
    if (guard.isNull() || indexOfSocket(socket) < 0) {
        return;
    }
    protocol::Iec104SlaveEvent event;
    while (session->takeEvent(&event)) {
        index = indexOfSocket(socket);
        if (index < 0) {
            return;
        }
        handleEvent(index, event, now);
        if (guard.isNull() || indexOfSocket(socket) < 0) {
            return;
        }
    }
    if (session->connectionLost()) {
        // 序号错：按规约断开，主站重连后用新会话。
        logError(QStringLiteral("调度转发会话错误 %1，断开主站连接").arg(static_cast<int>(fed)));
        socket->abort();
    }
}

void Iec104ForwardChannel::handleEvent(int index, const protocol::Iec104SlaveEvent& event,
                                       qint64 now)
{
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    switch (event.kind) {
        case protocol::Iec104EventGi:
            if (event.qoi == kStationQoi) {
                answerStationInterrogation(index, event.command.originator);
                return;
            }
            // 转发表没有分组列，组召唤（QOI 21..36）如实否定确认，不回数据。
            session->confirmCommand(event.command, false, now, &frames);
            break;
        case protocol::Iec104EventCommand:
            handleCommand(index, event.command);
            return;
        case protocol::Iec104EventRead:
            answerRead(index, event.command);
            return;
        case protocol::Iec104EventCounterInterrogation:
            // 转发表里的累计量点（RTPOWER）读遥脉断面，以 COT 37 应答，并回填主站源发地址 OA。
            session->answerCounterInterrogation(event.command.infoByte, counterPoints(), now,
                                                &frames, event.command.originator);
            break;
        default:
            // 本端不接受对时：否定确认，不改本机时钟。
            session->confirmCommand(event.command, false, now, &frames);
            break;
    }
    writeFrames(m_links.at(index).socket, frames);
}

void Iec104ForwardChannel::onSocketDisconnected()
{
    QTcpSocket* socket = qobject_cast<QTcpSocket*>(sender());
    const int index = indexOfSocket(socket);
    if (index < 0) {
        return;
    }
    for (int i = m_pending.size() - 1; i >= 0; --i) {
        if (m_pending.at(i).socket == socket) {
            m_pending.remove(i);
        }
    }
    delete m_links.at(index).session;
    m_links.remove(index);
    socket->deleteLater();
    scheduleReconnect();
    updateLinkState();
}

// 读断面，按点的类型编码。品质取 STATUS 的 IV、NT、SB、BL、OV（见 dispatch_convention.h）。
bool Iec104ForwardChannel::readPoint(const PointBinding& binding,
                                     protocol::Iec104SlavePoint* point, double* engValue) const
{
    if (engValue != nullptr) {
        *engValue = 0.0;
    }
    if (binding.role == protocol::RoleDigital) {
        rtdb::DigitalValue digital = rtdb::DigitalValue();
        if (!m_db->readYx(binding.signalId, &digital)) {
            return false;
        }
        formatDigitalPoint(binding, digital, point, engValue);
        return true;
    }
    if (binding.role == protocol::RolePower) {
        rtdb::PowerValue power = rtdb::PowerValue();
        if (!m_db->readPower(binding.signalId, &power)) {
            return false;
        }
        formatPowerPoint(binding, power, point, engValue);
        return true;
    }
    if (binding.role == protocol::RoleAnalog) {
        rtdb::AnalogValue analog = rtdb::AnalogValue();
        if (!m_db->readYc(binding.signalId, &analog)) {
            return false;
        }
        formatAnalogPoint(binding, analog, point, engValue);
        return true;
    }
    return false;
}

// 遥测按上送形式编码。越界截到边界并置 OV；值不是有限数时码值记 0 并置 IV，
// 免得每次扫描都当变化上送。
void Iec104ForwardChannel::encodeAnalog(const PointBinding& binding, double value,
                                        protocol::Iec104SlavePoint* point) const
{
    bool overflow = false;
    const bool finite = std::isfinite(value);
    const double usable = finite ? value : 0.0;
    switch (binding.analogForm) {
        case AnalogForm::Normalized:
            point->kind = protocol::Iec104PointNormalized;
            point->normalized =
                dispatchNormalizedOf(usable, binding.fullScale, &overflow, m_config.fullScaleCode);
            break;
        case AnalogForm::Scaled:
            point->kind = protocol::Iec104PointScaled;
            point->scaled = dispatchScaledOf(usable, binding.scaleFactor, &overflow);
            break;
        case AnalogForm::ShortFloat:
            point->kind = protocol::Iec104PointShortFloat;
            point->shortFloat = dispatchShortFloatOf(usable, &overflow);
            break;
    }
    if (!finite) {
        point->invalid = true;
    }
    if (overflow) {
        point->quality |= kForwardQualityOverflow;
    }
}

// 变化判断用的码值、工程值与品质：比较的是上送的码值，工程值的变化没有改变码值或未越死区时不上送。
Iec104ForwardChannel::PointState Iec104ForwardChannel::stateOf(
    const protocol::Iec104SlavePoint& point, double engValue, qint64 rawStatus)
{
    PointState state;
    state.known = true;
    state.substituted = (rawStatus & kForwardQualitySubstituted) != 0;
    state.engValue = engValue;
    const quint8 invalid = point.invalid ? kForwardQualityInvalid : 0;
    state.quality = static_cast<quint8>(point.quality | invalid);
    switch (point.kind) {
        case protocol::Iec104PointSingle:
            state.value = point.on ? 1.0 : 0.0;
            break;
        case protocol::Iec104PointDouble:
            state.value = point.doublePoint;
            break;
        case protocol::Iec104PointNormalized:
            state.value = point.normalized;
            break;
        case protocol::Iec104PointScaled:
            state.value = point.scaled;
            break;
        case protocol::Iec104PointShortFloat:
            state.value = point.shortFloat;
            break;
        case protocol::Iec104PointIntegrated:
            state.value = point.counter;
            break;
    }
    return state;
}

const ControlBinding* Iec104ForwardChannel::findControl(int pointId) const
{
    const QHash<int, int>::const_iterator it = m_controlIndex.constFind(pointId);
    if (it != m_controlIndex.constEnd()) {
        return &m_config.controls.at(it.value());
    }
    return 0;
}

bool Iec104ForwardChannel::writeFrames(QTcpSocket* socket, const QVector<QByteArray>& frames)
{
    if (frames.isEmpty()) {
        return true;
    }
    const QString peer = formatPeerEndpoint(socket->peerAddress(), socket->peerPort());
    for (int i = 0; i < frames.size(); ++i) {
        if (socket->bytesToWrite() > kMaxPendingWriteBytes) {
            logError(QStringLiteral("调度转发连接 %1 发送缓冲积压超过上限，断开连接")
                         .arg(socket->peerAddress().toString()));
            socket->abort();
            return false;
        }
        const QByteArray& frame = frames.at(i);
        socket->write(frame);
        if (!frame.isEmpty()) {
            emit trafficObserved(true, protocol::NetSideA, frame);
            emit peerTrafficObserved(true, protocol::NetSideA, frame, peer);
        }
    }
    return true;
}

// 站召唤：回断面全部点。总召唤不改变化检测的记录：别的主站连接还要靠它收到变化上送。
void Iec104ForwardChannel::answerStationInterrogation(int index, quint8 originator)
{
    const qint64 now = forwardNowMonoMs();
    refreshSnapshot(true, false);
    QVector<protocol::Iec104SlavePoint> points;
    points.reserve(m_config.points.size());
    for (int i = 0; i < m_config.points.size(); ++i) {
        // 累计量不在总召唤里，由电能召唤取。
        if (m_config.points.at(i).role == protocol::RolePower) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        if (decodePointFromSnapshot(i, &point)) {
            points.append(point);
        }
    }
    QVector<QByteArray> frames;
    m_links.at(index).session->answerGeneralInterrogation(kStationQoi, points, now, &frames,
                                                          originator);
    writeFrames(m_links.at(index).socket, frames);
}

QVector<protocol::Iec104SlavePoint> Iec104ForwardChannel::counterPoints()
{
    refreshSnapshot(false, true);
    QVector<protocol::Iec104SlavePoint> counters;
    for (int i = 0; i < m_config.points.size(); ++i) {
        if (m_config.points.at(i).role != protocol::RolePower) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        if (decodePointFromSnapshot(i, &point)) {
            counters.append(point);
        }
    }
    return counters;
}

void Iec104ForwardChannel::answerRead(int index, const protocol::Iec104SlaveCommand& command)
{
    const qint64 now = forwardNowMonoMs();
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    bool answered = false;
    const QHash<int, int>::const_iterator found =
        m_pointIdIndex.constFind(static_cast<int>(command.pointId));
    if (found != m_pointIdIndex.constEnd()) {
        protocol::Iec104SlavePoint point;
        if (readPoint(m_config.points.at(found.value()), &point)) {
            session->answerRead(point, now, &frames, command.originator);
            answered = true;
        }
    }
    for (int i = 0; i < m_config.points.size() && !answered; ++i) {
        if (m_config.points.at(i).pointId != static_cast<int>(command.pointId)) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        if (readPoint(m_config.points.at(i), &point)) {
            session->answerRead(point, now, &frames, command.originator);
            answered = true;
        }
    }
    if (!answered) {
        session->rejectCommand(command, protocol::Iec104CotUnknownObjectAddress, now, &frames);
    }
    writeFrames(m_links.at(index).socket, frames);
}

// 主站命令换成命令队列里的记录（约定见 scada 的 records.h）：类型取 control_type，操作取 oper_type，
// 设定值放 SETTINGVALUE。当转发表配置了 YCSCOPE/YCDDSCOPEMODEL（归一化）或非 1 的 SCALE（标度化）时，
// 先把调度规约码值反算成站内工程量并以 SetpointFloat 下传，避免归一化小数直通 Modbus/非同构通道。
bool Iec104ForwardChannel::commandValueOf(const protocol::Iec104SlaveCommand& command,
                                          const ControlBinding& binding,
                                          int fullScaleCode,
                                          rtdb::CommandValue* value)
{
    namespace ct = scada::control_type;
    value->OPERTYPE = command.on ? scada::oper_type::Close : scada::oper_type::Trip;
    value->SETTINGVALUE = 0.0;
    switch (command.typeId) {
        case protocol::C_SC_NA_1:
        case protocol::C_SC_TA_1:
            value->CONTROLTYPE = ct::SinglePoint;
            return true;
        case protocol::C_DC_NA_1:
        case protocol::C_DC_TA_1: {
            const int dcs = command.infoByte & 0x03;
            if (dcs != 1 && dcs != 2) {
                return false;
            }
            value->CONTROLTYPE = ct::DoublePoint;
            value->OPERTYPE = dcs == 2 ? scada::oper_type::Close : scada::oper_type::Trip;
            return true;
        }
        case protocol::C_SE_NA_1:
        case protocol::C_SE_TA_1:
            if (binding.dispatchFullScale > 0.0) {
                const double codeBase =
                    fullScaleCode > 0 ? static_cast<double>(fullScaleCode) : 32768.0;
                value->CONTROLTYPE = ct::SetpointFloat;
                value->SETTINGVALUE =
                    (static_cast<double>(command.integerValue) / codeBase)
                    * binding.dispatchFullScale;
            } else {
                // 未配置调度满度时保持原始 NVA（2^-15 定点数）透传，兼容既有一致性自检。
                value->CONTROLTYPE = ct::SetpointNormalized;
                value->SETTINGVALUE = command.integerValue / 32768.0;
            }
            break;
        case protocol::C_SE_NB_1:
        case protocol::C_SE_TB_1:
            if (binding.dispatchScaleFactor != 0.0
                && std::fabs(binding.dispatchScaleFactor - 1.0) > 1e-12) {
                value->CONTROLTYPE = ct::SetpointFloat;
                value->SETTINGVALUE =
                    static_cast<double>(command.integerValue) / binding.dispatchScaleFactor;
            } else {
                value->CONTROLTYPE = ct::SetpointScaled;
                value->SETTINGVALUE = command.integerValue;
            }
            break;
        case protocol::C_SE_NC_1:
        case protocol::C_SE_TC_1:
            value->CONTROLTYPE = ct::SetpointFloat;
            value->SETTINGVALUE = command.realValue;
            break;
        case protocol::C_RC_NA_1:
        case protocol::C_RC_TA_1: {
            // RCS：2 升一档记合，1 降一档记分；0、3 不允许。
            const int rcs = command.infoByte & 0x03;
            if (rcs != 1 && rcs != 2) {
                return false;
            }
            value->CONTROLTYPE = ct::RegulatingStep;
            value->OPERTYPE = rcs == 2 ? scada::oper_type::Close : scada::oper_type::Trip;
            return true;
        }
        default:
            return false;
    }
    // 设点的 OPERTYPE 一律记合。
    value->OPERTYPE = scada::oper_type::Close;
    return ct::settingInRange(value->CONTROLTYPE, value->SETTINGVALUE);
}

void Iec104ForwardChannel::handleCommand(int index, const protocol::Iec104SlaveCommand& command)
{
    const qint64 now = forwardNowMonoMs();
    const qint64 nowWall = QDateTime::currentMSecsSinceEpoch();
    QTcpSocket* socket = m_links.at(index).socket;
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    const ControlBinding* binding = findControl(static_cast<int>(command.pointId));
    if (binding == 0) {
        // 点号不认识：COT 47，命令不进队列。
        recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, nullptr,
                            scada::control_result::Rejected,
                            QStringLiteral("未知信息体地址 %1").arg(command.pointId));
        session->rejectCommand(command, protocol::Iec104CotUnknownObjectAddress, now, &frames);
        writeFrames(socket, frames);
        return;
    }
    if (protocol::iec104HasCp56(command.typeId)) {
        // 带 CP56Time2a 时标的命令（58..64）需校验时标有效且未超时漂移。
        const qint64 skew = command.hasTime
                                ? qAbs(command.absoluteTime.toMSecsSinceEpoch() - nowWall)
                                : kMaxCommandTimeSkewMs + 1;
        if (!command.hasTime || command.timeInvalid || skew > kMaxCommandTimeSkewMs) {
            recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, nullptr,
                                scada::control_result::Rejected, QStringLiteral("带时标命令时标无效或超时"));
            logError(QStringLiteral("调度带时标命令时标无效或超时（信号 %1），已拒绝")
                         .arg(static_cast<qlonglong>(binding->ctrlSignalId)));
            session->confirmCommand(command, false, now, &frames);
            writeFrames(socket, frames);
            return;
        }
    }
    rtdb::CommandValue value = rtdb::CommandValue();
    if (!commandValueOf(command, *binding, m_config.fullScaleCode, &value)) {
        // 位串命令、步调节的不允许取值、设定值超出类型范围：否定，绝不写进命令队列。
        recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, nullptr,
                            scada::control_result::Rejected, QStringLiteral("控制类型不支持或设定值越界"));
        session->confirmCommand(command, false, now, &frames);
        writeFrames(socket, frames);
        return;
    }
    // 选择、执行、撤销与直控阶段：核对本主站连接内的 SBO 选择有效窗口，禁止跨连接借用选择或超时陈旧选择；
    // 当通道配置 forwardRequireSwitchSbo 为真时，单点/双点开关类未先选择直接发 S/E=0 一律拒绝。
    const QHash<ControlKey, qint64>::const_iterator selIt =
        m_links.at(index).selectedControls.constFind(binding->key());
    const bool hasValidSelection =
        (selIt != m_links.at(index).selectedControls.constEnd() && selIt.value() > now);
    if (!hasValidSelection && selIt != m_links.at(index).selectedControls.constEnd()) {
        m_links[index].selectedControls.remove(binding->key());
    }
    const bool isSwitchCommand = (value.CONTROLTYPE == scada::control_type::SinglePoint
                                  || value.CONTROLTYPE == scada::control_type::DoublePoint);
    int controlStep = scada::control_phase::Executing;
    if (command.deactivate) {
        controlStep = scada::control_phase::Cancel;
    } else if (command.select) {
        controlStep = scada::control_phase::Selected;
    } else if (!hasValidSelection) {
        if (m_config.forwardRequireSwitchSbo && isSwitchCommand) {
            recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, &value,
                                scada::control_result::Rejected,
                                QStringLiteral("通道要求开关类遥控先选择后执行（SBO）"));
            logError(QStringLiteral("调度开关遥控未经选择直接执行被拒绝（信号 %1）")
                         .arg(static_cast<qlonglong>(binding->ctrlSignalId)));
            session->confirmCommand(command, false, now, &frames);
            writeFrames(socket, frames);
            return;
        }
        controlStep = scada::control_phase::Idle;
    }
    value.CTRLSIGNALID = binding->ctrlSignalId;
    value.targetKind = binding->targetKind;
    value.controlStep = controlStep;
    if (controlStep != scada::control_phase::Cancel) {
        QString blockReason;
        if (!controlEnabledByYx(&blockReason)) {
            recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, &value,
                                scada::control_result::Rejected, blockReason);
            logError(QStringLiteral("调度遥控被总投入信号闭锁，回否定确认（信号 %1）：%2")
                         .arg(static_cast<qlonglong>(binding->ctrlSignalId))
                         .arg(blockReason));
            session->confirmCommand(command, false, now, &frames);
            writeFrames(socket, frames);
            return;
        }
    }
    if (controlStep == scada::control_phase::Cancel
        || binding->targetKind == rtdb::SetpointTargetArpSet || m_wfChecker == nullptr
        || m_wfView == nullptr) {
        // 撤销或 ARPSET 遥设（五防规则表按 RTCONTROL 建键，避免跨表撞号）不经五防；没设五防入口时也不经五防。
        wf::CheckResult unchecked;
        unchecked.allowed = true;
        unchecked.wfResult = wf::WfResultNotChecked;
        unchecked.source = wf::CheckSource::NotChecked;
        onWfChecked(socket, command, value, unchecked);
        return;
    }
    wf::OperationRequest request;
    request.CTRLSIGNALID = value.CTRLSIGNALID;
    request.OPERTYPE = value.OPERTYPE;
    request.operatorName = m_operatorName;
    // 独立五防装置的结果在事件循环里才回来：那时主站可能已经断开，通道也可能已经停了。
    QPointer<Iec104ForwardChannel> self(this);
    QPointer<QTcpSocket> link(socket);
    m_wfChecker->check(request, *m_wfView,
                       [self, link, command, value](const wf::CheckResult& result) {
                           if (!self.isNull()) {
                               self->onWfChecked(link.data(), command, value, result);
                           }
                       });
}

void Iec104ForwardChannel::onWfChecked(QTcpSocket* socket,
                                       const protocol::Iec104SlaveCommand& command,
                                       const rtdb::CommandValue& value,
                                       const wf::CheckResult& result)
{
    const qint64 now = forwardNowMonoMs();
    const int index = socket == nullptr ? -1 : indexOfSocket(socket);
    if (index < 0) {
        logInfo(QStringLiteral("调度遥控五防校验完时主站已断开，不再下发（信号 %1）")
                    .arg(static_cast<qlonglong>(value.CTRLSIGNALID)));
        return;
    }
    protocol::Iec104SlaveSession* session = m_links.at(index).session;
    QVector<QByteArray> frames;
    if (!result.allowed) {
        recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, &value,
                            scada::control_result::Rejected, result.message);
        logError(QStringLiteral("调度遥控不允许下发，回否定确认（信号 %1）：%2")
                     .arg(static_cast<qlonglong>(value.CTRLSIGNALID))
                     .arg(result.message));
        session->confirmCommand(command, false, now, &frames);
        writeFrames(socket, frames);
        return;
    }
    if (result.permit == wf::Permit::BySetting || result.permit == wf::Permit::LockReleased) {
        // 五防没通过却允许下发（按设置允许、五防闭锁已退出）：照实记下，命令照实带五防结果。
        logInfo(QStringLiteral("调度遥控：%1（信号 %2）")
                    .arg(result.message)
                    .arg(static_cast<qlonglong>(value.CTRLSIGNALID)));
    }
    // 命令里的五防结果与人员按 arp_wf 的 controlOrderOf 填：调度遥控没有监护人、票号、项号。
    wf::OperationRequest request;
    request.CTRLSIGNALID = value.CTRLSIGNALID;
    request.OPERTYPE = value.OPERTYPE;
    request.operatorName = m_operatorName;
    const wf::ControlOrder order = wf::controlOrderOf(request, result);
    rtdb::CommandValue filled = value;
    filled.wfResult = order.wfResult;
    filled.wfRuleId = order.wfRuleId;
    rtdb::copyUtf8Field(order.operatorName.toUtf8().toStdString(), filled.operatorName,
                        sizeof(filled.operatorName));
    rtdb::copyUtf8Field(order.supervisorName.toUtf8().toStdString(), filled.supervisorName,
                        sizeof(filled.supervisorName));
    filled.ticketId = order.ticketId;
    filled.ticketItem = order.ticketItem;
    // 请求编号：scada 写这条请求的结论时带回，等待项按它对上（同一遥控同时有别的请求也不会对错）。
    filled.requestId = rtdb::newRequestId();
    // 来源：scada 按它判远方/就地（就地位置时拒调度来的命令），并写进 HTOPERATIONLOG.ORIGSTATION。
    filled.source = rtdb::CommandSourceDispatch;
    filled.sourcePort = m_config.port.PORTID;
    filled.sourceChannel = m_config.hostId;
    rtdb::copyUtf8Field(m_sourceName.toUtf8().toStdString(), filled.sourceName,
                        sizeof(filled.sourceName));
    // 控制全链路取证（布局 19）：写入调度主站规范化 IP:Port 与源发地址 OA，以及原始 ASDU 字节。
    const QString peerEp = formatPeerEndpoint(socket->peerAddress(), socket->peerPort());
    const QString peerWithOa =
        peerEp.isEmpty() ? QStringLiteral("OA=%1").arg(command.originator)
                         : QStringLiteral("%1 OA=%2").arg(peerEp).arg(command.originator);
    rtdb::copyUtf8Field(peerWithOa.toUtf8().toStdString(), filled.peerEndpoint,
                        sizeof(filled.peerEndpoint));
    filled.rawFrameLen = rtdb::copyRawFrame(command.asdu.constData(),
                                            static_cast<std::size_t>(command.asdu.size()),
                                            filled.rawFrame, sizeof(filled.rawFrame));
    filled.CURRENTTIMETAG = QDateTime::currentMSecsSinceEpoch();
    if (m_db->writeCommand(filled) != rtdb::kOk) {
        recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, &filled,
                            scada::control_result::Rejected, QStringLiteral("实时库命令队列满"));
        session->confirmCommand(command, false, now, &frames);
        writeFrames(socket, frames);
        return;
    }
    recordDispatchAudit(QStringLiteral("dispatch_rx"), socket, &command, &filled, -1, QString());
    const int controlStep = static_cast<int>(filled.controlStep);
    // 延后回送 ACTCON：等待 scada 完成远方/就地与状态机校验及装置确认后，在 finishControl 里按真实结论回送
    // ACTCON+ / ACTTERM+ 或 ACTCON-，绝不在入队瞬间抢回肯定 ACTCON+。
    PendingControl pending;
    pending.socket = socket;
    pending.command = command;
    pending.ctrlSignalId = filled.CTRLSIGNALID;
    pending.targetKind = static_cast<int>(filled.targetKind);
    pending.controlStep = controlStep;
    pending.requestId = filled.requestId;
    pending.deadlineMs = now + m_config.controlTimeoutMs;
    m_pending.append(pending);
}

void Iec104ForwardChannel::tickLinks(qint64 now)
{
    // 快照套接字句柄再遍历：writeFrames 触发背压 abort() 会同步修改 m_links，避免越界或跳链。
    const QVector<QPointer<QTcpSocket> > sockets = snapshotSockets();
    QVector<QPointer<QTcpSocket> > lost;
    for (int s = 0; s < sockets.size(); ++s) {
        QTcpSocket* socket = sockets.at(s).data();
        const int l = indexOfSocket(socket);
        if (l < 0) {
            continue;
        }
        // 正向隔离单向发帧遇发送缓冲半满时让出本轮流式吐帧，避免把套接字压爆后反复断开重连。
        if (forwardSender() && socket->bytesToWrite() >= kMaxPendingWriteBytes / 2) {
            continue;
        }
        QVector<QByteArray> frames;
        const protocol::SessionError error = m_links.at(l).session->onTick(now, &frames);
        const bool alive = writeFrames(socket, frames);
        if (error != protocol::SessionOk && alive && !sockets.at(s).isNull()) {
            logError(QStringLiteral("调度转发主站连接超时或序号错（错误 %1），断开")
                         .arg(static_cast<int>(error)));
            lost.append(sockets.at(s));
        }
    }
    // 断开会触发 onSocketDisconnected 改动连接表，放在遍历之后做。
    for (int i = 0; i < lost.size(); ++i) {
        if (!lost.at(i).isNull()) {
            lost.at(i)->abort();
        }
    }
}

void Iec104ForwardChannel::onScanTimer()
{
    const qint64 now = forwardNowMonoMs();
    applyScadaConclusions(now);
    expireControls(now);
    if (hasStartedLink()) {
        forwardSoe(now);
        // 整批快照读实时库断面，避免大点数下每 100ms 逐点调用 readYc/readYx。
        refreshSnapshot(true, false);
        PointList changes;
        for (int i = 0; i < m_config.points.size(); ++i) {
            const PointBinding& binding = m_config.points.at(i);
            // 累计量按电能召唤上送，不按变化上送。
            if (binding.role == protocol::RolePower) {
                continue;
            }
            // 转发 SOE 的遥信：正常变位走带时标 SOE 队列，但品质变化（如 IV/BL/NT/SB）与人工置数值变位
            // 不写进 SOE 队列，必须仍在此以 COT 3 上送调度。
            if (binding.soeTransfer && binding.role == protocol::RoleDigital) {
                protocol::Iec104SlavePoint point;
                double engValue = 0.0;
                qint64 rawStatus = 0;
                if (!decodePointFromSnapshot(i, &point, &engValue, &rawStatus)) {
                    continue;
                }
                // 检修态（scada::quality::Test = 0x100）：站内刷新并标检修，对上抑制突发上送，且保留检修前转发基线。
                if ((rawStatus & 0x100) != 0) {
                    continue;
                }
                const PointState current = stateOf(point, engValue, rawStatus);
                PointState& state = m_states[i];
                if (!state.known) {
                    state = current;
                    continue;
                }
                const bool qualityChanged = (state.quality != current.quality);
                // SBFLAG=0 时 current.quality 已剥离 SB 位，必须按断面原始 STATUS 的置数位检测人工置数/解置数值变位。
                const bool manualChanged =
                    (current.substituted || state.substituted)
                    && (state.value != current.value);
                state = current;
                if (qualityChanged || manualChanged) {
                    changes.append(point);
                }
                continue;
            }
            protocol::Iec104SlavePoint point;
            double engValue = 0.0;
            qint64 rawStatus = 0;
            if (!decodePointFromSnapshot(i, &point, &engValue, &rawStatus)) {
                continue;
            }
            if ((rawStatus & 0x100) != 0) {
                continue;
            }
            const PointState current = stateOf(point, engValue, rawStatus);
            PointState& state = m_states[i];
            if (state.known && state.quality == current.quality) {
                if (binding.role == protocol::RoleAnalog && binding.ycDeadband > 0.0
                    && std::isfinite(current.engValue) && std::isfinite(state.engValue)) {
                    if (std::fabs(current.engValue - state.engValue) < binding.ycDeadband) {
                        continue;
                    }
                } else if (state.value == current.value) {
                    continue;
                }
            }
            state = current;
            changes.append(point);
        }
        sendChangesToStarted(changes, now);
    } else {
        // 无任何已激活（STARTDT）主站连接时跳过断面全量快照，并跟进 SOE 游标到末尾，
        // 避免无连接或主站仅建 TCP 未 STARTDT 时积压陈旧 SOE 在激活瞬间爆喷或溢出补发。
        m_soeCursor = m_db->cursorAtEnd(rtdb::kQueueSoe);
    }
    if (forwardSender() && m_nextPushMs > 0 && now >= m_nextPushMs) {
        pushRound(now);
    }
    tickLinks(now);
    updateLinkState();
}

void Iec104ForwardChannel::forwardSoe(qint64 now)
{
    PointList events;
    bool resynced = false;
    for (int round = 0; round < 8; ++round) {
        std::vector<rtdb::SoeValue> records;
        std::uint64_t lost = 0;
        const int got = m_db->readSoeSince(&m_soeCursor, &records, kSoeBatch, &lost);
        if (lost > 0 && !resynced) {
            // 游标落后到已被覆盖：这段 SOE 找不回来，对 SOE 转发点补发一次断面，保证主站的状态正确。
            logError(QStringLiteral("调度转发 SOE 游标落后，跳过 %1 条，对 SOE 转发点补发断面")
                         .arg(static_cast<qulonglong>(lost)));
            resendSoePoints(now);
            resynced = true;
        }
        for (std::size_t i = 0; i < records.size(); ++i) {
            // 检修态（scada::quality::Test = 0x100）抑制突发 SOE 上送调度，防检修试验误报跳闸。
            if ((records[i].STATUS & 0x100) != 0) {
                continue;
            }
            const PointBinding* point = findSoePoint(records[i].YXSIGNALID);
            if (point == 0) {
                continue;
            }
            const quint8 quality =
                dispatchQualityOf(records[i].STATUS, m_config.forwardSubstituted);
            protocol::Iec104SlavePoint event;
            event.pointId = static_cast<quint32>(point->pointId);
            fillForwardDigitalPoint(records[i].REALVALUE, quality, &event);
            event.hasTime = true;
            event.time = QDateTime::fromMSecsSinceEpoch(records[i].CURRENTTIMETAG);
            events.append(event);
        }
        if (got < kSoeBatch) {
            break;
        }
    }
    sendChangesToStarted(events, now);
}

void Iec104ForwardChannel::resendSoePoints(qint64 now)
{
    refreshSnapshot(true, false);
    PointList batch;
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& binding = m_config.points.at(i);
        if (!binding.soeTransfer || binding.role != protocol::RoleDigital) {
            continue;
        }
        protocol::Iec104SlavePoint point;
        double engValue = 0.0;
        qint64 rawStatus = 0;
        if (!decodePointFromSnapshot(i, &point, &engValue, &rawStatus)) {
            continue;
        }
        m_states[i] = stateOf(point, engValue, rawStatus);
        batch.append(point);
    }
    sendChangesToStarted(batch, now);
}

void Iec104ForwardChannel::sendChangesToStarted(const PointList& points, qint64 now)
{
    if (points.isEmpty()) {
        return;
    }
    QVector<QByteArray> asdus;
    const Qt::TimeSpec timeSpec = m_config.iec104.cp56Local ? Qt::LocalTime : Qt::UTC;
    const QVector<QPointer<QTcpSocket> > sockets = snapshotSockets();
    for (int s = 0; s < sockets.size(); ++s) {
        QTcpSocket* socket = sockets.at(s).data();
        const int l = indexOfSocket(socket);
        if (l < 0 || !m_links.at(l).session->started()) {
            continue;
        }
        if (asdus.isEmpty()) {
            // 多路调度主站共享同一批 COT 3 打包结果，避免每路重复排序与编帧。
            protocol::Iec104SlaveSession::packChanges(
                points, static_cast<quint16>(m_config.commonAddress), timeSpec, now, &asdus);
            if (asdus.isEmpty()) {
                return;
            }
        }
        QVector<QByteArray> frames;
        if (m_links.at(l).session->sendPrepackedAsdus(asdus, now, &frames) != protocol::SessionOk) {
            logError(QStringLiteral("调度转发发送队列已满，主站长期不确认，丢弃 %1 个变化")
                         .arg(points.size()));
        }
        writeFrames(socket, frames);
    }
}

const PointBinding* Iec104ForwardChannel::findSoePoint(qint64 signalId) const
{
    const QHash<qint64, int>::const_iterator it = m_soeIndex.constFind(signalId);
    if (it != m_soeIndex.constEnd()) {
        return &m_config.points.at(it.value());
    }
    return 0;
}

void Iec104ForwardChannel::applyScadaConclusions(qint64 now)
{
    std::vector<rtdb::ControlResult> rows;
    for (;;) {
        rows.clear();
        std::uint64_t lost = 0;
        const int got = m_db->readControlResultSince(&m_resultCursor, &rows, kResultBatch, &lost);
        if (lost != 0) {
            logError(QStringLiteral("调度转发读遥控结论落后，跳过 %1 条")
                         .arg(static_cast<qulonglong>(lost)));
        }
        for (std::size_t r = 0; r < rows.size(); ++r) {
            const rtdb::ControlResult& row = rows.at(r);
            // 只看 scada 写的结论（前置自己的回执由 scada 确认后另写结论），按请求编号对等待项：
            // 选择、执行的成功是 scada 收到设备回执后给的，拒绝、超时是 scada 判的。
            if (row.source != rtdb::ControlResultSourceScada || row.requestId == 0) {
                continue;
            }
            for (int i = 0; i < m_pending.size(); ++i) {
                const PendingControl pending = m_pending.at(i);
                if (pending.requestId != row.requestId) {
                    continue;
                }
                m_pending.remove(i);
                const bool success = row.resultCode == scada::control_result::Success;
                if (!success) {
                    logError(QStringLiteral("调度遥控没有成功，回否定（信号 %1，阶段 %2）：%3")
                                 .arg(static_cast<qlonglong>(row.CTRLSIGNALID))
                                 .arg(static_cast<int>(row.controlStep))
                                 .arg(QString::fromUtf8(
                                     rtdb::utf8Field(row.reason, sizeof(row.reason)).c_str())));
                }
                finishControl(pending, success, now);
                break;
            }
        }
        if (got < kResultBatch) {
            break;
        }
    }
}

void Iec104ForwardChannel::expireControls(qint64 now)
{
    for (int l = 0; l < m_links.size(); ++l) {
        QHash<ControlKey, qint64>& selected = m_links[l].selectedControls;
        QHash<ControlKey, qint64>::iterator it = selected.begin();
        while (it != selected.end()) {
            if (it.value() <= now) {
                it = selected.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (int i = m_pending.size() - 1; i >= 0; --i) {
        if (m_pending.at(i).deadlineMs > now) {
            continue;
        }
        const PendingControl pending = m_pending.at(i);
        m_pending.remove(i);
        logError(QStringLiteral("调度遥控等设备结果超时，回否定（信号 %1）")
                     .arg(static_cast<qlonglong>(pending.ctrlSignalId)));
        finishControl(pending, false, now);
    }
}

void Iec104ForwardChannel::finishControl(const PendingControl& pending, bool success, qint64 now)
{
    const int index = indexOfSocket(pending.socket);
    if (index < 0) {
        // 主站已经断开，不再回复。
        return;
    }
    Link& link = m_links[index];
    protocol::Iec104SlaveSession* session = link.session;
    QVector<QByteArray> frames;
    const ControlKey ctrlKey(pending.targetKind, pending.ctrlSignalId);
    if (pending.command.select) {
        if (success) {
            link.selectedControls.insert(ctrlKey, now + m_config.controlTimeoutMs);
        } else {
            link.selectedControls.remove(ctrlKey);
        }
        session->confirmCommand(pending.command, success, now, &frames);
    } else if (pending.command.deactivate) {
        link.selectedControls.remove(ctrlKey);
        session->confirmCommand(pending.command, success, now, &frames);
    } else {
        link.selectedControls.remove(ctrlKey);
        if (success) {
            // scada 与装置均已受理并完成执行：先回肯定 ACTCON+，再回肯定 ACTTERM+。
            // 注意 confirmCommand/terminateCommand 内部会清空输出缓冲，须分别接收再顺序合并发送。
            QVector<QByteArray> termFrames;
            session->confirmCommand(pending.command, true, now, &frames);
            session->terminateCommand(pending.command, true, now, &termFrames);
            frames += termFrames;
        } else {
            // scada 拒绝、装置拒绝或超时：仅回否定 ACTCON-，不发误导性的 ACTCON+。
            session->confirmCommand(pending.command, false, now, &frames);
        }
    }
    if (m_auditLog != nullptr && m_auditLog->isEnabled()) {
        ControlAuditRecord rec;
        rec.utcMs = QDateTime::currentMSecsSinceEpoch();
        rec.monoMs = now;
        rec.event = QStringLiteral("dispatch_ack");
        rec.lane = QStringLiteral("dispatch");
        rec.portId = m_config.port.PORTID;
        rec.channelId = m_config.hostId;
        rec.requestId = pending.requestId;
        rec.targetKind = pending.targetKind;
        rec.signalId = pending.ctrlSignalId;
        rec.controlStep = pending.controlStep;
        rec.originator = static_cast<int>(pending.command.originator);
        rec.resultCode =
            success ? scada::control_result::Success : scada::control_result::Rejected;
        rec.peerEndpoint =
            formatPeerEndpoint(pending.socket->peerAddress(), pending.socket->peerPort());
        rec.sourceName = m_sourceName;
        if (!frames.isEmpty()) {
            rec.rawFrame = frames.first();
        }
        m_auditLog->record(rec);
    }
    writeFrames(pending.socket, frames);
}

}  // namespace front
}  // namespace arp
