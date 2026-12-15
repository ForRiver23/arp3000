#include "arp/front/port_channel.h"

#include <QtCore/QDateTime>
#include <QtCore/QTimer>

#include "arp/front/control_audit_log.h"
#include "arp/front/front_log.h"
#include "arp/front/rtdb_sink.h"
#include "arp/front/serial_transport.h"
#include "arp/front/session_driver.h"
#include "arp/front/tcp_client_transport.h"
#include "arp/front/tcp_server_transport.h"
#include "arp/protocol/dual_net.h"
#include "arp/protocol/iec104_asdu.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"
#include "arp/protocol/modbus_types.h"
#include "arp/scada/records.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace arp {
namespace front {

namespace {

// 断线后传输按这个间隔重连。
const int kReconnectMs = 1000;
// 热备升主后的建链宽限期：在此期间保留同步来的热备有效断面，超时仍未建链才置 IV。
const int kHotStandbyGraceMs = 5000;
// 宽限期满时若通道已连上正处于协议握手/RCB 使能（LinkStateOpening），顺延一次避免闪 IV。
const int kHotStandbyExtendMs = 10000;

qint64 pointKey(protocol::PointRole role, int pointId)
{
    return (static_cast<qint64>(role) << 32) | static_cast<quint32>(pointId);
}

qint64 failedPointKey(const PointBinding& point)
{
    // 按（角色，信号号）区分失败点，避免同一端口多台从站共用寄存器地址时互相覆盖。
    return (static_cast<qint64>(point.role) << 48) ^ point.signalId;
}

QString linkStateName(int state)
{
    switch (state) {
        case protocol::LinkStateDown:
            return QStringLiteral("断开");
        case protocol::LinkStateOpening:
            return QStringLiteral("建立中");
        case protocol::LinkStateUp:
            return QStringLiteral("已连接");
        case protocol::LinkStateStopped:
            return QStringLiteral("已停止");
        case protocol::LinkStateTimeout:
            return QStringLiteral("超时");
        default:
            return QStringLiteral("未知");
    }
}

QString sideName(int netSide)
{
    return netSide == protocol::NetSideB ? QStringLiteral("B") : QStringLiteral("A");
}

// 同一条错误日志的最短间隔：装置一直回坏帧时每轮都失败，不能刷屏。
const qint64 kLogThrottleMs = 60000;

// Modbus 异常码的含义（Modbus Application Protocol V1.1b3 第 7 节）。
QString modbusExceptionName(int code)
{
    switch (code) {
        case 1:
            return QStringLiteral("非法功能码");
        case 2:
            return QStringLiteral("非法数据地址");
        case 3:
            return QStringLiteral("非法数据值");
        case 4:
            return QStringLiteral("从站设备故障");
        case 5:
            return QStringLiteral("确认");
        case 6:
            return QStringLiteral("从站设备忙");
        case 8:
            return QStringLiteral("存储奇偶校验错");
        case 10:
            return QStringLiteral("网关路径不可用");
        case 11:
            return QStringLiteral("网关目标设备无应答");
        default:
            return QStringLiteral("未定义");
    }
}

}  // namespace

PortChannel::PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : QObject(parent),
      m_driver(nullptr),
      m_config(config),
      m_pointIndex(),
      m_addrPointIndex(),
      m_controlIndex(),
      m_scheduler(),
      m_hasActiveControl(false),
      m_activeControl(),
      m_pumpScheduled(false),
      m_statusYxIds(),
      m_lastStatusYx(),
      m_invalidDevices(),
      m_sink(sink),
      m_transports{nullptr, nullptr},
      m_running(false),
      m_rebuildPending(false),
      m_rebuilds(0),
      m_linkWasUp(false),
      m_pointsInvalid(false),
      m_hotGraceExtended(false),
      m_hotGraceTimer(new QTimer(this)),
      m_auditLog(nullptr),
      m_activeNetSide(protocol::NetSideA),
      m_activeTxFrame(),
      m_activeRxFrame()
{
    connect(this, SIGNAL(trafficObserved(bool, int, QByteArray)), this,
            SLOT(onControlTraffic(bool, int, QByteArray)));
    ControlSchedulerConfig schedCfg;
    schedCfg.ctrlBurst = m_config.ctrlBurst;
    schedCfg.pollGuardMs = m_config.pollGuardMs;
    schedCfg.manualHoldMs = m_config.manualHoldMs;
    schedCfg.ctrlQueueLimit = m_config.ctrlQueueLimit;
    m_scheduler.setConfig(schedCfg);
    m_hotGraceTimer->setSingleShot(true);
    m_hotGraceTimer->setInterval(kHotStandbyGraceMs);
    connect(m_hotGraceTimer, SIGNAL(timeout()), this, SLOT(onHotGraceTimeout()));
    const int defaultAddr = (m_config.kind == PortKind::Iec104) ? m_config.commonAddress
                                                                : m_config.slaveAddress;
    // 同一角色同一点号配了多次时取第一条，与原来的线性查找一致。
    for (int i = m_config.points.size() - 1; i >= 0; --i) {
        const PointBinding& point = m_config.points.at(i);
        m_pointIndex.insert(pointKey(point.role, point.pointId), i);
        const int effAddr = point.deviceAddress >= 0 ? point.deviceAddress : defaultAddr;
        m_addrPointIndex.insert(
            PointAddrKey(effAddr, static_cast<int>(point.role), point.pointId), i);
        if (point.deviceAddress < 0) {
            m_addrPointIndex.insert(
                PointAddrKey(-1, static_cast<int>(point.role), point.pointId), i);
        }
    }
    for (int i = m_config.controls.size() - 1; i >= 0; --i) {
        m_controlIndex.insert(m_config.controls.at(i).key(), i);
    }
    collectStatusYxIds(m_config.binding);
    for (int i = 0; i < m_config.extraBindings.size(); ++i) {
        collectStatusYxIds(m_config.extraBindings.at(i));
    }
}

void PortChannel::collectStatusYxIds(const protocol::DualNetBinding& binding)
{
    const qint64 ids[6] = {binding.aYxId, binding.bYxId, binding.aChannelUsingYxId,
                           binding.bChannelUsingYxId, binding.card1YxId, binding.card2YxId};
    for (int i = 0; i < 6; ++i) {
        if (ids[i] > 0) {
            m_statusYxIds.insert(ids[i]);
        }
    }
}

void PortChannel::writeStatusYxIfChanged(qint64 signalId, int value, int status, qint64 timeMs)
{
    if (m_sink == nullptr || signalId <= 0) {
        return;
    }
    const QHash<qint64, int>::const_iterator prev = m_lastStatusYx.constFind(signalId);
    if (prev != m_lastStatusYx.constEnd() && prev.value() == value && status == 0) {
        return;
    }
    m_sink->writeDigital(signalId, value, status, timeMs);
    if (status == 0) {
        m_lastStatusYx.insert(signalId, value);
    }
}

void PortChannel::writeInitialDualNetDown()
{
    if (m_sink == nullptr || m_statusYxIds.isEmpty()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (QSet<qint64>::const_iterator it = m_statusYxIds.constBegin();
         it != m_statusYxIds.constEnd(); ++it) {
        writeStatusYxIfChanged(*it, 0, 0, now);
    }
}

PortChannel::~PortChannel()
{
    delete m_driver;
    m_driver = nullptr;
}

bool PortChannel::start(QString* error, bool preserveHotImage)
{
    if (m_running) {
        return true;
    }
    if (!createTransports(error)) {
        return false;
    }
    m_running = true;
    m_linkWasUp = false;
    m_pointsInvalid = false;
    m_hotGraceExtended = false;
    m_invalidDevices.clear();
    m_lastStatusYx.clear();
    if (!buildSession()) {
        *error = name() + QStringLiteral(" 无法建立会话");
        m_running = false;
        return false;
    }
    connectDriver();
    if (preserveHotImage) {
        // 热备升主：保留主机同步过来的有效断面，避免切换瞬间全站刷 IV 风暴；超时仍未建链再置无效。
        m_hotGraceTimer->setInterval(kHotStandbyGraceMs);
        m_hotGraceTimer->start();
    } else {
        // 通讯建立（链路通、总召或第一轮轮询）之前，断面上这些点的值是前置上次运行时留下的，或者根本没有：
        // 先置无效（值保持），链路通了由新数据写回有效。前置崩溃重启、装置一开始就不应答时都不留死数据。
        invalidatePoints(QStringLiteral("通讯建立前"));
    }
    m_driver->start();
    if (dualRequested() && !preserveHotImage && !m_driver->sideOpen(protocol::NetSideA)
        && !m_driver->sideOpen(protocol::NetSideB)) {
        // 双网启动瞬间尚未连通任何一侧时，先写入可信的 0 值，确保全断时主接线图直接显示红框「中断」。
        writeInitialDualNetDown();
    }
    return true;
}

void PortChannel::stop(bool invalidateOnStop)
{
    m_running = false;
    m_rebuildPending = false;
    m_hotGraceTimer->stop();
    clearQueuedControls(invalidateOnStop ? rtdb::AutoFailed : rtdb::AutoStaleEpoch);
    if (m_driver != nullptr) {
        // 主动停机（含主机降备待命）前先断开驱动信号，避免底层关套接字同步触发 transportDisconnected 把断面错刷成 IV。
        disconnect(m_driver, nullptr, this, nullptr);
        m_driver->stop();
    }
    onStopping();
    if (m_hasActiveControl) {
        completeActiveControl(invalidateOnStop ? arp::scada::control_result::Timeout
                                               : arp::scada::control_result::Rejected);
    }
    if (invalidateOnStop) {
        // 前置停了就没人刷新这些点：置无效，不让人机、历史、转发把停住的值当成现场值。
        invalidatePoints(QStringLiteral("端口停止"));
    }
}

const PortConfig& PortChannel::config() const
{
    return m_config;
}

int PortChannel::linkState() const
{
    return m_driver != nullptr ? m_driver->linkState() : static_cast<int>(protocol::LinkStateDown);
}

int PortChannel::rebuildCount() const
{
    return m_rebuilds;
}

int PortChannel::netSideState(int netSide) const
{
    if (transport(netSide) == nullptr) {
        return -1;
    }
    return m_driver != nullptr && m_driver->sideOpen(netSide) ? 1 : 0;
}

QString PortChannel::peerEndpointForSide(int netSide) const
{
    if (protocol::isSerialPortType(m_config.port.PORTTYPE)
        || protocol::isCanPortType(m_config.port.PORTTYPE)) {
        if (netSide == protocol::NetSideB && !m_config.deviceNameB.isEmpty()) {
            return m_config.deviceNameB;
        }
        return m_config.deviceName;
    }
    if (!protocol::isNetworkPortType(m_config.port.PORTTYPE)) {
        return QString();
    }
    const protocol::NetLink& net = m_config.port.net;
    const bool sideB = (netSide == protocol::NetSideB);
    const QString addr =
        (sideB && !net.PARANETADDRB.isEmpty()) ? net.PARANETADDRB : net.PARANETADDR;
    int port = sideB ? (m_config.binding.portB > 0 ? m_config.binding.portB : net.PARANETPORT)
                     : (m_config.binding.portA > 0 ? m_config.binding.portA : net.PARANETPORT);
    if (port <= 0 && m_config.kind == PortKind::Iec61850) {
        port = 102;
    }
    if (addr.isEmpty()) {
        return QString();
    }
    return port > 0 ? QStringLiteral("%1:%2").arg(addr).arg(port) : addr;
}

void PortChannel::setAuditLog(ControlAuditLog* log)
{
    m_auditLog = log;
}

void PortChannel::recordAudit(const QString& event, const ScheduledCommand& cmd, int netSide,
                              const QByteArray& frame, int resultCode, const QString& note)
{
    if (m_auditLog == nullptr || !m_auditLog->isEnabled()) {
        return;
    }
    ControlAuditRecord rec;
    rec.utcMs = QDateTime::currentMSecsSinceEpoch();
    rec.monoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    rec.event = event;
    rec.lane = cmd.isAuto ? QStringLiteral("A") : QStringLiteral("M");
    rec.portId = m_config.port.PORTID;
    rec.channelId = cmd.command.sourceChannel;
    rec.requestId = cmd.command.requestId;
    rec.autoReqSeq = cmd.autoReqSeq;
    rec.targetKind = static_cast<int>(cmd.command.targetKind);
    rec.signalId = cmd.command.CTRLSIGNALID;
    rec.controlType = static_cast<int>(cmd.command.CONTROLTYPE);
    rec.operType = static_cast<int>(cmd.command.OPERTYPE);
    rec.controlStep = static_cast<int>(cmd.command.controlStep);
    rec.value = cmd.command.SETTINGVALUE;
    rec.originator = -1;
    rec.resultCode = resultCode;
    rec.peerEndpoint = peerEndpointForSide(netSide);
    rec.sourceName = QString::fromUtf8(
        rtdb::utf8Field(cmd.command.sourceName, sizeof(cmd.command.sourceName)).c_str());
    rec.rawFrame = frame;
    rec.note = note;
    m_auditLog->record(rec);
}

namespace {

bool isLikelyControlReplyBytes(PortKind kind, const QByteArray& bytes)
{
    if (bytes.isEmpty()) {
        return false;
    }
    if (kind == PortKind::Iec104) {
        // 全双工 104 链路上周期上送的遥测/遥信/S/U 帧不能覆写污染在途遥控的回执取证帧：
        // 仅当收到带控制/设点/步调节类型标识（TI 45..51 或 58..64）的 I 帧时才记录为控制回执帧。
        int pos = 0;
        while (pos + 2 <= bytes.size()) {
            if (static_cast<quint8>(bytes.at(pos)) != 0x68) {
                ++pos;
                continue;
            }
            const int len = static_cast<quint8>(bytes.at(pos + 1));
            if (len < 4 || pos + 2 + len > bytes.size()) {
                break;
            }
            if ((static_cast<quint8>(bytes.at(pos + 2)) & 0x01) == 0 && len >= 5) {
                const int ti = static_cast<quint8>(bytes.at(pos + 6));
                if ((ti >= 45 && ti <= 51) || (ti >= 58 && ti <= 64)) {
                    return true;
                }
            }
            pos += 2 + len;
        }
        return false;
    }
    if (kind == PortKind::Iec61850) {
        // 61850 主动上送报告为 MMS Unconfirmed-PDU（0xA3），控制应答为 Confirmed-Response/Error（0xA1/0xA2）或命令终止；
        // 若整包仅含 0xA3 主动报告且不含 0xA1/0xA2，不覆盖控制取证回执帧。
        const bool hasConfirmedResp = bytes.contains('\xA1') || bytes.contains('\xA2');
        if (!hasConfirmedResp && bytes.contains('\xA3')) {
            return false;
        }
    }
    return true;
}

}  // namespace

void PortChannel::onControlTraffic(bool sent, int netSide, const QByteArray& bytes)
{
    if (!m_hasActiveControl || bytes.isEmpty()) {
        return;
    }
    if (sent) {
        if (m_activeTxFrame.isEmpty()) {
            m_activeNetSide = netSide;
            m_activeTxFrame = bytes;
            recordAudit(QStringLiteral("device_tx"), m_activeControl, netSide, bytes, -1, QString());
        }
    } else if (isLikelyControlReplyBytes(m_config.kind, bytes)) {
        m_activeNetSide = netSide;
        m_activeRxFrame = bytes;
    }
}

void PortChannel::onLinkUp() {}

void PortChannel::onLinkStateChanged(int state)
{
    Q_UNUSED(state);
}

bool PortChannel::handleLinkTimeout()
{
    return false;
}

void PortChannel::onStopping() {}

bool PortChannel::supportsCommand(const ControlBinding& binding,
                                  const rtdb::CommandValue& command) const
{
    Q_UNUSED(binding);
    Q_UNUSED(command);
    return false;
}

bool PortChannel::isControlBusy() const
{
    return false;
}

bool PortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    Q_UNUSED(item);
    return false;
}

bool PortChannel::isPollDueForScheduler() const
{
    return false;
}

void PortChannel::runScheduledPoll() {}

quint32 PortChannel::activeRoleEpoch() const
{
    if (m_sink == nullptr || m_sink->db() == nullptr) {
        return 0u;
    }
    return static_cast<quint32>(m_sink->db()->roleEpoch());
}

void PortChannel::writeAutoAck(const AutoAckNotice& notice)
{
    if (m_sink == nullptr || m_sink->db() == nullptr) {
        return;
    }
    int slot = notice.mailboxSlot;
    if (notice.key.id != 0) {
        rtdb::AutoSetpointRequest probe = rtdb::AutoSetpointRequest::empty();
        if (slot < 0 || !m_sink->db()->readAutoSetpointAt(slot, &probe, nullptr)
            || static_cast<int>(probe.targetKind) != notice.key.targetKind
            || probe.targetId != notice.key.id) {
            slot = m_sink->db()->findAutoSetpointSlot(notice.key.targetKind, notice.key.id);
        }
    }
    if (slot < 0) {
        return;
    }
    m_sink->db()->ackAutoSetpointAt(slot, notice.response);
}

bool PortChannel::handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command)
{
    if (!supportsCommand(binding, command)) {
        return false;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    AutoAckNotice evicted;
    bool hasEvicted = false;
    if (!m_scheduler.enqueueManual(binding, command, nowMono, &evicted, &hasEvicted)) {
        reportControl(static_cast<int>(command.targetKind), command.CTRLSIGNALID,
                      static_cast<int>(command.controlStep), arp::scada::control_result::Rejected,
                      QString(), QByteArray(), QByteArray(), command.requestId);
        return true;
    }
    if (hasEvicted) {
        writeAutoAck(evicted);
    }
    pumpControlScheduler();
    return true;
}

bool PortChannel::offerAutoSetpoint(int mailboxSlot,
                                    const ControlBinding& binding,
                                    const rtdb::AutoSetpointRequest& req,
                                    quint32 activeEpoch)
{
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    AutoAckNotice immediate;
    bool hasImmediate = false;
    const bool accepted =
        m_scheduler.offerAuto(mailboxSlot, binding, req, activeEpoch, nowMono, &immediate,
                              &hasImmediate);
    if (hasImmediate) {
        writeAutoAck(immediate);
    }
    if (accepted) {
        pumpControlScheduler();
    }
    return accepted;
}

const ControlBinding* PortChannel::findControl(qint64 ctrlSignalId) const
{
    return findControl(rtdb::SetpointTargetControl, ctrlSignalId);
}

const ControlBinding* PortChannel::findControl(int targetKind, qint64 id) const
{
    const QHash<ControlKey, int>::const_iterator found =
        m_controlIndex.constFind(ControlKey(targetKind, id));
    if (found == m_controlIndex.constEnd()) {
        return nullptr;
    }
    return &m_config.controls.at(found.value());
}

const ControlScheduler& PortChannel::controlScheduler() const
{
    return m_scheduler;
}

ControlScheduler& PortChannel::scheduler()
{
    return m_scheduler;
}

bool PortChannel::hasActiveScheduledControl() const
{
    return m_hasActiveControl;
}

const ScheduledCommand& PortChannel::activeScheduledControl() const
{
    return m_activeControl;
}

void PortChannel::reportControl(qint64 ctrlSignalId, int controlStep, int result)
{
    reportControl(rtdb::SetpointTargetControl, ctrlSignalId, controlStep, result);
}

void PortChannel::reportControl(int targetKind, qint64 ctrlSignalId, int controlStep, int result,
                                const QString& peerEndpoint, const QByteArray& txFrame,
                                const QByteArray& rxFrame, qint64 requestId)
{
    emit controlFinished(ctrlSignalId, controlStep, result);
    if (m_sink != nullptr) {
        m_sink->writeControlResult(ctrlSignalId, controlStep, result,
                                   QDateTime::currentMSecsSinceEpoch(), targetKind,
                                   peerEndpoint, txFrame, rxFrame, requestId);
    }
}

void PortChannel::completeActiveControl(int result)
{
    if (!m_hasActiveControl) {
        return;
    }
    ScheduledCommand done = m_activeControl;
    const int activeSide = m_activeNetSide;
    const QByteArray txFrame = m_activeTxFrame;
    const QByteArray rxFrame =
        result == arp::scada::control_result::Timeout ? QByteArray() : m_activeRxFrame;
    const ControlKey key(static_cast<int>(done.command.targetKind), done.command.CTRLSIGNALID);
    m_scheduler.unlockRegisterRange(key);
    recordAudit(QStringLiteral("device_rx"), done, activeSide, rxFrame, result, QString());

    if (done.isAuto && done.binding.setpointSbo
        && done.command.controlStep == arp::scada::control_phase::Selected
        && result == arp::scada::control_result::Success) {
        // SBO 自动遥调选择成功后立即转入执行阶段，完成闭环后统一回写邮箱。
        m_activeControl.command.controlStep = arp::scada::control_phase::Executing;
        m_activeTxFrame.clear();
        m_activeRxFrame.clear();
        if (startScheduledCommand(m_activeControl)) {
            return;
        }
        result = arp::scada::control_result::Rejected;
    }

    m_hasActiveControl = false;
    m_activeControl = ScheduledCommand();
    m_activeTxFrame.clear();
    m_activeRxFrame.clear();

    if (!done.isAuto) {
        m_scheduler.clearLastAutoSent(key);
        reportControl(static_cast<int>(done.command.targetKind), done.command.CTRLSIGNALID,
                      static_cast<int>(done.command.controlStep), result,
                      peerEndpointForSide(activeSide), txFrame, rxFrame, done.command.requestId);
    } else {
        const bool ok = (result == arp::scada::control_result::Success);
        m_scheduler.recordAutoSentResult(key, done.command.SETTINGVALUE, ok);
        AutoAckNotice notice;
        notice.mailboxSlot = done.mailboxSlot;
        notice.key = key;
        notice.response.ackReqSeq = done.autoReqSeq;
        notice.response.state = ok ? rtdb::AutoDone
                                   : (result == arp::scada::control_result::Timeout
                                          ? rtdb::AutoExpired
                                          : rtdb::AutoFailed);
        notice.response.resultCode = result;
        notice.response.lastSentValue = m_scheduler.lastSentAutoValue(key);
        notice.response.ackMonoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
        writeAutoAck(notice);
    }
    scheduleControlPump();
}

void PortChannel::clearQueuedControls(int autoClearState)
{
    QVector<rtdb::CommandValue> droppedManual;
    QVector<AutoAckNotice> droppedAuto;
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    m_scheduler.clearQueued(autoClearState, nowMono, &droppedManual, &droppedAuto);
    for (int i = 0; i < droppedManual.size(); ++i) {
        const rtdb::CommandValue& cmd = droppedManual.at(i);
        reportControl(static_cast<int>(cmd.targetKind), cmd.CTRLSIGNALID,
                      static_cast<int>(cmd.controlStep), arp::scada::control_result::Rejected,
                      QString(), QByteArray(), QByteArray(), cmd.requestId);
    }
    for (int i = 0; i < droppedAuto.size(); ++i) {
        writeAutoAck(droppedAuto.at(i));
    }
}

void PortChannel::notePollForScheduler()
{
    m_scheduler.notePollExecuted(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()));
}

void PortChannel::scheduleControlPump()
{
    if (m_pumpScheduled || m_scheduler.totalQueuedCount() == 0) {
        return;
    }
    m_pumpScheduled = true;
    QTimer::singleShot(0, this, SLOT(pumpControlScheduler()));
}

void PortChannel::pumpControlScheduler()
{
    m_pumpScheduled = false;
    while (m_running && !m_hasActiveControl && !isControlBusy()
           && m_scheduler.totalQueuedCount() > 0) {
        const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
        if (m_scheduler.shouldYieldToPoll(isPollDueForScheduler(), nowMono)) {
            runScheduledPoll();
            return;
        }
        ScheduledCommand next;
        QVector<AutoAckNotice> expiredAcks;
        const bool got = m_scheduler.takeNext(nowMono, activeRoleEpoch(), &next, &expiredAcks);
        for (int i = 0; i < expiredAcks.size(); ++i) {
            writeAutoAck(expiredAcks.at(i));
        }
        if (!got) {
            return;
        }
        m_hasActiveControl = true;
        m_activeControl = next;
        m_activeNetSide = protocol::NetSideA;
        m_activeTxFrame.clear();
        m_activeRxFrame.clear();
        if (!startScheduledCommand(next)) {
            completeActiveControl(arp::scada::control_result::Rejected);
            continue;
        }
        // 若 startScheduledCommand 内部已同步调用 completeActiveControl，循环继续处理下一条；
        // 否则命令已在途，退出等待对端回执。
        if (m_hasActiveControl) {
            return;
        }
    }
}

const PortConfig& PortChannel::portConfig() const
{
    return m_config;
}

ByteTransport* PortChannel::transport(int netSide) const
{
    return m_transports[netSide == protocol::NetSideB ? 1 : 0];
}

bool PortChannel::dualRequested() const
{
    if (forwardReceiver()) {
        // 正向隔离只用 A 网一侧。
        return false;
    }
    const protocol::DualNetBinding& binding = m_config.binding;
    const bool asked = binding.doubleNet != 0 || binding.bDoubleNet != 0;
    if (!protocol::isNetworkPortType(m_config.port.PORTTYPE)) {
        // 串口/CAN 没有地址，双通道的条件是配置要求双网且给出了 B 侧设备名。
        return asked && !m_config.deviceNameB.isEmpty();
    }
    return asked && !m_config.port.net.PARANETADDR.isEmpty() &&
           !m_config.port.net.PARANETADDRB.isEmpty();
}

RtdbSink* PortChannel::sink() const
{
    return m_sink;
}

const PointBinding* PortChannel::findPoint(protocol::PointRole role, int pointId) const
{
    const QHash<qint64, int>::const_iterator found =
        m_pointIndex.constFind(pointKey(role, pointId));
    if (found == m_pointIndex.constEnd()) {
        return nullptr;
    }
    return &m_config.points.at(found.value());
}

const PointBinding* PortChannel::findPoint(int deviceAddress, protocol::PointRole role,
                                           int pointId) const
{
    const QHash<PointAddrKey, int>::const_iterator exact =
        m_addrPointIndex.constFind(PointAddrKey(deviceAddress, static_cast<int>(role), pointId));
    if (exact != m_addrPointIndex.constEnd()) {
        return &m_config.points.at(exact.value());
    }
    if (deviceAddress == static_cast<int>(protocol::kIec104BroadcastAddress)) {
        return findPoint(role, pointId);
    }
    // 仅回退未显式绑定装置地址（deviceAddress < 0）的点，严禁跨装置串点。
    const QHash<PointAddrKey, int>::const_iterator fallback =
        m_addrPointIndex.constFind(PointAddrKey(-1, static_cast<int>(role), pointId));
    if (fallback != m_addrPointIndex.constEnd()) {
        return &m_config.points.at(fallback.value());
    }
    return nullptr;
}

void PortChannel::setTransports(ByteTransport* sideA, ByteTransport* sideB)
{
    m_transports[0] = sideA;
    m_transports[1] = sideB;
}

bool PortChannel::createTransports(QString* error)
{
    if (m_transports[0] != nullptr) {
        return true;
    }
    if (protocol::isSerialPortType(m_config.port.PORTTYPE)
        || protocol::isCanPortType(m_config.port.PORTTYPE)) {
        // 串口/CAN：A 侧用 DEVICENAME，双通道时 B 侧用 DEVICENAMEB。参数来自 CFGCOMMPORT 的 PARAASYN* 列。
        if (m_config.deviceName.isEmpty()) {
            *error = name() + QStringLiteral(" 没有串口设备名（本机键 DEVICENAME）");
            return false;
        }
        protocol::SerialLink serialLink = m_config.port.serial;
        if (protocol::isCanPortType(m_config.port.PORTTYPE)
            && !protocol::serialLinkUsable(serialLink)) {
            // 组态库对 CAN 口（PORTTYPE=1）只填 PARACANMODE/PARACANSPEED，不填异步串口参数；
            // 经串口转 CAN 网关打开时补齐合法缺省 115200 8N1，避免被串口校验 100% 拒绝打开。
            serialLink.PARAASYNBAUD = 115200;
            serialLink.PARAASYNDATABIT = 8;
            serialLink.PARAASYNSTOPBIT = protocol::SerialStopBitsOne;
            serialLink.PARAASYNCHECKBIT = protocol::SerialParityNone;
        }
        SerialTransport* serialA = new SerialTransport(this);
        serialA->setDeviceName(m_config.deviceName);
        serialA->setSerialLink(serialLink);
        serialA->setReconnectIntervalMs(kReconnectMs);
        m_transports[0] = serialA;
        if (dualRequested()) {
            SerialTransport* serialB = new SerialTransport(this);
            serialB->setDeviceName(m_config.deviceNameB);
            serialB->setSerialLink(serialLink);
            serialB->setReconnectIntervalMs(kReconnectMs);
            m_transports[1] = serialB;
        }
        return true;
    }
    if (!protocol::isNetworkPortType(m_config.port.PORTTYPE)) {
        *error = name()
                 + QStringLiteral(" 端口类型 %1 无法建立传输层（仅支持 COM 2..5、ETH 6、CAN 1）")
                       .arg(m_config.port.PORTTYPE);
        return false;
    }
    const protocol::NetLink& net = m_config.port.net;
    if (forwardReceiver()) {
        // 正向隔离的接收方：隔离装置只许高安全区一侧发起连接，这边监听 PARANETPORT，并启用单向静默断连防半开死连。
        TcpServerTransport* server = new TcpServerTransport(this);
        server->setListenPort(net.PARANETPORT);
        if (m_config.iec104.oneWayTimeoutSec > 0) {
            server->setIdleTimeoutMs(m_config.iec104.oneWayTimeoutSec * 1000);
        }
        m_transports[0] = server;
        return true;
    }
    const protocol::DualNetBinding& binding = m_config.binding;
    const bool dual = dualRequested();

    // 每侧端口：有 RTUNITINFO 的 PORTA、PORTB 就用它，否则用 PARANETPORT。与 DualNetPath::portFor
    // 一致。
    const int portA = binding.portA > 0 ? binding.portA : net.PARANETPORT;
    TcpClientTransport* sideA = new TcpClientTransport(this);
    sideA->setEndpoint(net.PARANETADDR, portA);
    sideA->setReconnectIntervalMs(kReconnectMs);
    m_transports[0] = sideA;

    if (dual) {
        const int portB = binding.portB > 0 ? binding.portB : net.PARANETPORT;
        TcpClientTransport* sideB = new TcpClientTransport(this);
        sideB->setEndpoint(net.PARANETADDRB, portB);
        sideB->setReconnectIntervalMs(kReconnectMs);
        m_transports[1] = sideB;
    }
    return true;
}

void PortChannel::connectDriver()
{
    connect(m_driver, SIGNAL(linkStateChanged(int)), this, SLOT(onDriverLinkState(int)));
    connect(m_driver, SIGNAL(sideChanged(int, bool)), this, SLOT(onDriverSideChanged(int, bool)));
    connect(m_driver, SIGNAL(sessionErrorRaised(int)), this, SLOT(onDriverSessionError(int)));
    connect(m_driver, SIGNAL(transportError(int, QString)), this,
            SLOT(onDriverTransportError(int, QString)));
    connect(m_driver, SIGNAL(transportDisconnected()), this, SLOT(onDriverTransportDisconnected()));
    connect(m_driver, SIGNAL(yxWritesReady(QVector<arp::protocol::YxFieldWrite>)), this,
            SLOT(onDriverYxWrites(QVector<arp::protocol::YxFieldWrite>)));
    connect(m_driver, SIGNAL(trafficObserved(bool, int, QByteArray)), this,
            SIGNAL(trafficObserved(bool, int, QByteArray)));
}

void PortChannel::scheduleRebuild()
{
    if (m_rebuildPending) {
        return;
    }
    m_rebuildPending = true;
    // 不在驱动自己的信号回调里删除驱动，等本轮事件处理完再重建。
    QTimer::singleShot(0, this, SLOT(rebuildSession()));
}

void PortChannel::rebuildSession()
{
    m_rebuildPending = false;
    if (!m_running) {
        return;
    }
    if (m_driver != nullptr) {
        // 会话判超时或序号错时连接可能还连着：先断开再重连，两端序号才一起从 0 开始。
        // 断开前先解除信号，免得断开通知再排一次重建。
        disconnect(m_driver, nullptr, this, nullptr);
        m_driver->stop();
    }
    delete m_driver;
    m_driver = nullptr;
    clearQueuedControls(rtdb::AutoFailed);
    destroySession();
    ++m_rebuilds;
    if (!buildSession()) {
        logError(name() + QStringLiteral(" 重建会话失败"));
        m_running = false;
        emit linkStateChanged(linkState());
        return;
    }
    connectDriver();
    logInfo(name() + QStringLiteral(" 会话已重建，序号复位"));
    m_driver->start();
    // 旧驱动的信号已经解除，新会话的状态要另外告诉订阅方。
    emit linkStateChanged(linkState());
}

bool PortChannel::forwardReceiver() const
{
    return m_config.kind == PortKind::Iec104 && m_config.iec104.isolation == Isolation::Forward
           && protocol::isNetworkPortType(m_config.port.PORTTYPE);
}

QString PortChannel::name() const
{
    return QStringLiteral("端口 %1").arg(static_cast<qlonglong>(m_config.port.PORTID));
}

void PortChannel::onDriverLinkState(int state)
{
    if (state == protocol::LinkStateTimeout && handleLinkTimeout()) {
        // 多从站共总线场景下仅单台从站无应答，已由子类隔离该从站，不触发整口置 IV 与重建。
        return;
    }
    logInfo(name() + QStringLiteral(" 链路状态：") + linkStateName(state));
    onLinkStateChanged(state);
    emit linkStateChanged(state);
    if (state == protocol::LinkStateUp) {
        m_hotGraceTimer->stop();
        m_linkWasUp = true;
        m_pointsInvalid = false;
        onLinkUp();
    } else if (state == protocol::LinkStateTimeout) {
        m_hotGraceTimer->stop();
        m_scheduler.clearLastAutoSent();
        invalidatePoints(QStringLiteral("通讯中断"));
        scheduleRebuild();
    } else if (state == protocol::LinkStateDown && m_linkWasUp) {
        m_scheduler.clearLastAutoSent();
        invalidatePoints(QStringLiteral("通讯中断"));
    }
}

void PortChannel::onHotGraceTimeout()
{
    if (m_running && !m_linkWasUp) {
        if (!m_hotGraceExtended && linkState() == protocol::LinkStateOpening) {
            m_hotGraceExtended = true;
            m_hotGraceTimer->setInterval(kHotStandbyExtendMs);
            m_hotGraceTimer->start();
            return;
        }
        invalidatePoints(QStringLiteral("切换后建链超时"));
    }
}

void PortChannel::invalidatePoints(const QString& why)
{
    if (m_pointsInvalid || m_sink == nullptr) {
        return;
    }
    m_pointsInvalid = true;
    m_polledDigital.clear();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<std::int64_t> analogIds;
    std::vector<std::int64_t> digitalIds;
    std::vector<std::int64_t> powerIds;
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& point = m_config.points.at(i);
        if (point.role == protocol::RoleAnalog) {
            analogIds.push_back(point.signalId);
        } else if (point.role == protocol::RoleDigital) {
            // 通道/网卡状态遥信由前置本地直接观测维护，双网全断时保持有效 0 值，严禁打上 IV。
            if (!m_statusYxIds.contains(point.signalId)) {
                digitalIds.push_back(point.signalId);
            }
        } else if (point.role == protocol::RolePower) {
            powerIds.push_back(point.signalId);
        }
    }
    m_sink->markInvalidBatch(analogIds, digitalIds, powerIds, now);
    const int marked = static_cast<int>(analogIds.size() + digitalIds.size() + powerIds.size());
    logError(name() + QStringLiteral(" %1，%2 个点置为无效").arg(why).arg(marked));
}

void PortChannel::invalidateDevicePoints(int deviceAddress, const QString& why)
{
    if (m_sink == nullptr || m_invalidDevices.contains(deviceAddress)) {
        return;
    }
    m_invalidDevices.insert(deviceAddress);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::vector<std::int64_t> analogIds;
    std::vector<std::int64_t> digitalIds;
    std::vector<std::int64_t> powerIds;
    const int defaultAddr = (m_config.kind == PortKind::Iec104) ? m_config.commonAddress
                                                                : m_config.slaveAddress;
    for (int i = 0; i < m_config.points.size(); ++i) {
        const PointBinding& point = m_config.points.at(i);
        const int effAddr = point.deviceAddress >= 0 ? point.deviceAddress : defaultAddr;
        if (effAddr != deviceAddress) {
            continue;
        }
        if (point.role == protocol::RoleAnalog) {
            analogIds.push_back(point.signalId);
        } else if (point.role == protocol::RoleDigital) {
            if (!m_statusYxIds.contains(point.signalId)) {
                m_polledDigital.remove(point.signalId);
                digitalIds.push_back(point.signalId);
            }
        } else if (point.role == protocol::RolePower) {
            powerIds.push_back(point.signalId);
        }
    }
    if (!analogIds.empty() || !digitalIds.empty() || !powerIds.empty()) {
        m_sink->markInvalidBatch(analogIds, digitalIds, powerIds, now);
        const int marked =
            static_cast<int>(analogIds.size() + digitalIds.size() + powerIds.size());
        logError(name() + QStringLiteral(" 装置 %1 %2，%3 个点置为无效（同口其余装置照常轮询）")
                              .arg(deviceAddress)
                              .arg(why)
                              .arg(marked));
    }
}

void PortChannel::markDeviceOnline(int deviceAddress)
{
    if (m_invalidDevices.remove(deviceAddress)) {
        logInfo(name() + QStringLiteral(" 装置 %1 通讯恢复").arg(deviceAddress));
    }
}

void PortChannel::markPointInvalid(const PointBinding& point)
{
    if (point.role == protocol::RoleDigital) {
        m_polledDigital.remove(point.signalId);
    }
    if (m_sink != nullptr) {
        m_sink->markInvalid(point.role, point.signalId, QDateTime::currentMSecsSinceEpoch());
    }
}

void PortChannel::writePolledDigital(qint64 yxSignalId, double value, qint64 timeMs)
{
    if (m_sink == nullptr) {
        return;
    }
    // 断面里已经是这个值、品质有效：不再入队。断面也不重写，免得盖掉 scada 回写的品质和未确认标志。
    const QHash<qint64, double>::const_iterator last = m_polledDigital.constFind(yxSignalId);
    if (last != m_polledDigital.constEnd() && last.value() == value) {
        return;
    }
    if (m_sink->writeDigital(yxSignalId, value, 0, timeMs) == rtdb::kOk) {
        m_polledDigital.insert(yxSignalId, value);
    }
}

void PortChannel::logThrottled(qint64 key, const QString& text)
{
    const qint64 now = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    LogThrottle& entry = m_logThrottle[key];
    if (entry.lastMs != 0 && now - entry.lastMs < kLogThrottleMs) {
        entry.suppressed += 1;
        return;
    }
    QString line = text;
    if (entry.suppressed > 0) {
        line += QStringLiteral("（上一条之后同样的失败另有 %1 次未记）").arg(entry.suppressed);
    }
    entry.lastMs = now;
    entry.suppressed = 0;
    logError(line);
}

void PortChannel::pointReadFailed(const PointBinding& point, const QString& detail)
{
    logThrottled(point.signalId,
                 name() + QStringLiteral(" 信号 %1 读取失败：%2，只置本点无效")
                              .arg(static_cast<qlonglong>(point.signalId))
                              .arg(detail));
    const qint64 key = failedPointKey(point);
    if (m_failedPoints.contains(key)) {
        // 已经置过无效、还没恢复：不每轮重复写断面和队列。
        return;
    }
    m_failedPoints.insert(key, 1);
    markPointInvalid(point);
}

void PortChannel::pointReadOk(const PointBinding& point)
{
    if (m_failedPoints.remove(failedPointKey(point)) > 0) {
        m_logThrottle.remove(point.signalId);
        logInfo(name() + QStringLiteral(" 信号 %1 读取恢复").arg(static_cast<qlonglong>(point.signalId)));
    }
}

void PortChannel::applyModbusRead(const protocol::ModbusMessage& message)
{
    if (message.signalId == 0) {
        // 没有对上请求的应答（Modbus TCP 事务号不对，多是迟到的旧应答）：会话已经丢开它接着等，这里只记一笔。
        logThrottled(0, name() + QStringLiteral(" 收到与当前请求对不上的应答（会话错误 %1），已丢弃")
                                     .arg(static_cast<int>(message.error)));
        return;
    }
    PointBinding point;
    point.role = message.role;
    point.pointId = message.channel;
    point.signalId = message.signalId;
    const QString where = QStringLiteral("点 %1，功能码 %2，地址 %3")
                              .arg(message.channel)
                              .arg(message.function)
                              .arg(message.channel);
    if (message.exception) {
        pointReadFailed(point, QStringLiteral("装置异常应答，异常码 %1（%2）（%3）")
                                   .arg(message.exceptionCode)
                                   .arg(modbusExceptionName(message.exceptionCode))
                                   .arg(where));
        return;
    }
    if (message.error != protocol::SessionOk) {
        pointReadFailed(point, QStringLiteral("应答格式不对，会话错误 %1（%2）")
                                   .arg(static_cast<int>(message.error))
                                   .arg(where));
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (message.role == protocol::RoleDigital && !message.coils.isEmpty()) {
        pointReadOk(point);
        writePolledDigital(message.signalId, message.coils.at(0) ? 1.0 : 0.0, now);
    } else if (message.role == protocol::RoleDigital && !message.registers.isEmpty()) {
        pointReadOk(point);
        writePolledDigital(message.signalId, message.registers.at(0) != 0 ? 1.0 : 0.0, now);
    } else if (message.role == protocol::RoleAnalog && !message.registers.isEmpty()) {
        pointReadOk(point);
        if (m_sink != nullptr) {
            const PointBinding* full =
                findPoint(static_cast<int>(message.slaveAddress), protocol::RoleAnalog,
                          message.channel);
            const double raw = static_cast<double>(message.registers.at(0));
            const double eng = full != nullptr ? applyPointEngineering(*full, raw) : raw;
            m_sink->writeAnalog(message.signalId, eng, 0, now);
        }
    } else if (message.role == protocol::RolePower && !message.registers.isEmpty()) {
        pointReadOk(point);
        if (m_sink != nullptr) {
            const PointBinding* full =
                findPoint(static_cast<int>(message.slaveAddress), protocol::RolePower,
                          message.channel);
            const double raw = static_cast<double>(message.registers.at(0));
            const double eng = full != nullptr ? applyPointEngineering(*full, raw) : raw;
            m_sink->writePower(message.signalId, eng, 0, now);
        }
    }
}

namespace {

const int kModbusMaxBlockCoils = 2000;
const int kModbusMaxBlockRegisters = 120;
const std::int64_t kModbusQualityInvalid = 0x80;

int effectiveModbusFunction(const PortConfig& config, const PointBinding& pt)
{
    if (pt.modbusFunction > 0) {
        return pt.modbusFunction;
    }
    if (pt.role == protocol::RoleDigital) {
        return config.modbusDigitalFunction > 0
                   ? config.modbusDigitalFunction
                   : static_cast<int>(protocol::ModbusReadDiscreteInputs);
    }
    return config.modbusAnalogFunction > 0
               ? config.modbusAnalogFunction
               : static_cast<int>(protocol::ModbusReadHoldingRegisters);
}

ModbusDataType effectiveModbusDataType(const PortConfig& config, const PointBinding& pt)
{
    if (pt.role == protocol::RoleDigital) {
        return ModbusDataType::Uint16;
    }
    if (pt.modbusDataType != ModbusDataType::Default) {
        return pt.modbusDataType;
    }
    return config.modbusAnalogType != ModbusDataType::Default ? config.modbusAnalogType
                                                              : ModbusDataType::Uint16;
}

int effectiveModbusWidth(const PortConfig& config, const PointBinding& pt)
{
    if (pt.role == protocol::RoleDigital) {
        return 1;
    }
    return modbusRegisterWidth(effectiveModbusDataType(config, pt));
}

protocol::ModbusByteOrder effectiveModbusByteOrder(const PortConfig& config, const PointBinding& pt)
{
    if (pt.modbusByteOrder >= 0 && pt.modbusByteOrder <= 3) {
        return static_cast<protocol::ModbusByteOrder>(pt.modbusByteOrder);
    }
    if (pt.modbusWordSwap >= 0) {
        return pt.modbusWordSwap != 0 ? protocol::ModbusByteOrder::LowFirst
                                      : protocol::ModbusByteOrder::Normal;
    }
    if (config.modbusByteOrder != protocol::ModbusByteOrder::Normal) {
        return config.modbusByteOrder;
    }
    return config.modbusWordSwap ? protocol::ModbusByteOrder::LowFirst
                                 : protocol::ModbusByteOrder::Normal;
}

bool pointBelongsToUnit(const PointBinding& pt, const ModbusUnitRuntime& mu)
{
    if (mu.unitId > 0) {
        return pt.unitId == mu.unitId;
    }
    return pt.unitId == 0 && (pt.deviceAddress < 0 || pt.deviceAddress == mu.slaveAddress);
}

PointBinding findUnitPointByDeviceIndex(const PortConfig& config, const ModbusUnitRuntime& mu,
                                        protocol::PointRole role, int deviceIndex)
{
    for (int i = 0; i < config.points.size(); ++i) {
        const PointBinding& pt = config.points.at(i);
        if (pt.role == role && pointBelongsToUnit(pt, mu) && pt.unitPointNo > 0
            && pt.unitPointNo == deviceIndex) {
            return pt;
        }
    }
    for (int i = 0; i < config.points.size(); ++i) {
        const PointBinding& pt = config.points.at(i);
        if (pt.role == role && pointBelongsToUnit(pt, mu) && pt.unitPointNo <= 0
            && pt.pointId == deviceIndex) {
            return pt;
        }
    }
    PointBinding empty;
    empty.role = role;
    empty.unitId = mu.unitId;
    empty.unitPointNo = deviceIndex;
    empty.deviceAddress = mu.slaveAddress;
    return empty;
}

protocol::SessionError bindModbusReadByMode(const protocol::ModbusPoint& pt,
                                            protocol::ModbusFunction fn, quint8 slave,
                                            quint16 quantity, bool allowExtendedUnitId,
                                            protocol::ModbusRequest* out)
{
    return allowExtendedUnitId
               ? protocol::ModbusTcpSession::bindRead(pt, fn, slave, quantity, out)
               : protocol::ModbusRtuSession::bindRead(pt, fn, slave, quantity, out);
}

protocol::SessionError bindModbusWriteCoilsByMode(const protocol::ModbusPoint& pt,
                                                  protocol::ModbusFunction fn, quint8 slave,
                                                  const QVector<quint8>& coils,
                                                  bool allowExtendedUnitId,
                                                  protocol::ModbusRequest* out)
{
    return allowExtendedUnitId
               ? protocol::ModbusTcpSession::bindWriteCoils(pt, fn, slave, coils, out)
               : protocol::ModbusRtuSession::bindWriteCoils(pt, fn, slave, coils, out);
}

protocol::SessionError bindModbusWriteRegsByMode(const protocol::ModbusPoint& pt,
                                                 protocol::ModbusFunction fn, quint8 slave,
                                                 const QVector<quint16>& regs,
                                                 bool allowExtendedUnitId,
                                                 protocol::ModbusRequest* out)
{
    return allowExtendedUnitId
               ? protocol::ModbusTcpSession::bindWriteRegisters(pt, fn, slave, regs, out)
               : protocol::ModbusRtuSession::bindWriteRegisters(pt, fn, slave, regs, out);
}

struct ModbusPointSortItem {
    quint8 slave;
    int function;
    int channel;
    int width;
    int order;
    PointBinding point;
};

bool compareModbusPointItems(const ModbusPointSortItem& a, const ModbusPointSortItem& b)
{
    if (a.slave != b.slave) {
        return a.slave < b.slave;
    }
    if (a.function != b.function) {
        return a.function < b.function;
    }
    if (a.channel != b.channel) {
        return a.channel < b.channel;
    }
    return a.order < b.order;
}

}  // namespace

QVector<ModbusReadBlock> PortChannel::buildModbusReadBlocks(const PortConfig& config)
{
    QVector<ModbusReadBlock> blocks;
    if (config.points.isEmpty()) {
        return blocks;
    }

    QVector<bool> pointHandled(config.points.size(), false);
    for (int u = 0; u < config.modbusUnits.size(); ++u) {
        const ModbusUnitRuntime& mu = config.modbusUnits.at(u);
        if (!mu.model.hasPollSegments()) {
            continue;
        }
        for (int p = 0; p < config.points.size(); ++p) {
            if (pointBelongsToUnit(config.points.at(p), mu)) {
                pointHandled[p] = true;
            }
        }
        const quint8 slave =
            static_cast<quint8>(mu.slaveAddress >= 0 ? mu.slaveAddress : config.slaveAddress);

        for (int s = 0; s < mu.model.ycSegments.size(); ++s) {
            const protocol::ModbusYcSegment& seg = mu.model.ycSegments.at(s);
            ModbusReadBlock blk;
            blk.slaveAddress = slave;
            blk.function = seg.functionCode;
            blk.role = protocol::RoleAnalog;
            blk.startChannel = seg.startAddr;
            blk.quantity = seg.registerCount;
            blk.segmentMode = ModbusReadBlock::ModelYc;
            blk.ycSegment = seg;
            blk.points.reserve(seg.decodedPointCount);
            for (int k = 0; k < seg.decodedPointCount; ++k) {
                const PointBinding pt = findUnitPointByDeviceIndex(
                    config, mu, protocol::RoleAnalog, static_cast<int>(seg.deviceIndex) + k);
                if (blk.requestSignalId <= 0 && pt.signalId > 0) {
                    blk.requestSignalId = pt.signalId;
                }
                blk.points.append(pt);
            }
            if (blk.requestSignalId > 0) {
                blocks.append(blk);
            }
        }

        for (int s = 0; s < mu.model.yxSegments.size(); ++s) {
            const protocol::ModbusYxSegment& seg = mu.model.yxSegments.at(s);
            ModbusReadBlock blk;
            blk.slaveAddress = slave;
            blk.function = seg.functionCode;
            blk.role = protocol::RoleDigital;
            blk.startChannel = seg.startAddr;
            blk.quantity = seg.count;
            blk.segmentMode = ModbusReadBlock::ModelYx;
            blk.yxSegment = seg;
            blk.points.reserve(seg.decodedPointCount);
            for (int k = 0; k < seg.decodedPointCount; ++k) {
                const PointBinding pt = findUnitPointByDeviceIndex(
                    config, mu, protocol::RoleDigital, static_cast<int>(seg.deviceIndex) + k);
                if (blk.requestSignalId <= 0 && pt.signalId > 0) {
                    blk.requestSignalId = pt.signalId;
                }
                blk.points.append(pt);
            }
            if (blk.requestSignalId > 0) {
                blocks.append(blk);
            }
        }

        for (int s = 0; s < mu.model.ymSegments.size(); ++s) {
            const protocol::ModbusYmSegment& seg = mu.model.ymSegments.at(s);
            ModbusReadBlock blk;
            blk.slaveAddress = slave;
            blk.function = seg.functionCode;
            blk.role = protocol::RolePower;
            blk.startChannel = seg.startAddr;
            blk.quantity = seg.registerCount;
            blk.segmentMode = ModbusReadBlock::ModelYm;
            blk.ymSegment = seg;
            blk.points.reserve(seg.decodedPointCount);
            for (int k = 0; k < seg.decodedPointCount; ++k) {
                const PointBinding pt = findUnitPointByDeviceIndex(
                    config, mu, protocol::RolePower, static_cast<int>(seg.deviceIndex) + k);
                if (blk.requestSignalId <= 0 && pt.signalId > 0) {
                    blk.requestSignalId = pt.signalId;
                }
                blk.points.append(pt);
            }
            if (blk.requestSignalId > 0) {
                blocks.append(blk);
            }
        }
    }

    if (!config.modbusBlockRead) {
        for (int i = 0; i < config.points.size(); ++i) {
            if (pointHandled.at(i)) {
                continue;
            }
            const PointBinding& pt = config.points.at(i);
            if (pt.pointId < 0 || pt.pointId > 65535) {
                continue;
            }
            const int width = effectiveModbusWidth(config, pt);
            if (pt.pointId + width > 65536) {
                continue;
            }
            ModbusReadBlock blk;
            blk.slaveAddress = static_cast<quint8>(
                pt.deviceAddress >= 0 ? pt.deviceAddress : config.slaveAddress);
            blk.function = effectiveModbusFunction(config, pt);
            blk.role = pt.role;
            blk.startChannel = static_cast<quint16>(pt.pointId);
            blk.quantity = static_cast<quint16>(width);
            blk.requestSignalId = pt.signalId;
            blk.points.append(pt);
            blocks.append(blk);
        }
        return blocks;
    }

    QVector<ModbusPointSortItem> items;
    items.reserve(config.points.size());
    for (int i = 0; i < config.points.size(); ++i) {
        if (pointHandled.at(i)) {
            continue;
        }
        const PointBinding& pt = config.points.at(i);
        if (pt.pointId < 0 || pt.pointId > 65535) {
            continue;
        }
        const int width = effectiveModbusWidth(config, pt);
        if (pt.pointId + width > 65536) {
            continue;
        }
        ModbusPointSortItem item;
        item.slave = static_cast<quint8>(
            pt.deviceAddress >= 0 ? pt.deviceAddress : config.slaveAddress);
        item.function = effectiveModbusFunction(config, pt);
        item.channel = pt.pointId;
        item.width = width;
        item.order = i;
        item.point = pt;
        items.append(item);
    }
    std::sort(items.begin(), items.end(), compareModbusPointItems);

    for (int i = 0; i < items.size(); ++i) {
        const ModbusPointSortItem& it = items.at(i);
        const bool bitFunc = (it.function == protocol::ModbusReadCoils
                              || it.function == protocol::ModbusReadDiscreteInputs);
        const int maxQty = bitFunc ? kModbusMaxBlockCoils : kModbusMaxBlockRegisters;
        if (!blocks.isEmpty()) {
            ModbusReadBlock& cur = blocks.last();
            const int curEnd = static_cast<int>(cur.startChannel) + static_cast<int>(cur.quantity);
            const int nextEnd = it.channel + it.width;
            if (cur.segmentMode == ModbusReadBlock::LegacyBlock && cur.slaveAddress == it.slave
                && cur.function == it.function && it.channel <= curEnd
                && (nextEnd - static_cast<int>(cur.startChannel)) <= maxQty) {
                if (nextEnd > curEnd) {
                    cur.quantity = static_cast<quint16>(nextEnd - static_cast<int>(cur.startChannel));
                }
                cur.points.append(it.point);
                continue;
            }
        }
        ModbusReadBlock blk;
        blk.slaveAddress = it.slave;
        blk.function = it.function;
        blk.role = it.point.role;
        blk.startChannel = static_cast<quint16>(it.channel);
        blk.quantity = static_cast<quint16>(it.width);
        blk.requestSignalId = it.point.signalId;
        blk.points.append(it.point);
        blocks.append(blk);
    }
    return blocks;
}

QVector<ModbusReadBlock> PortChannel::splitModbusReadBlock(const ModbusReadBlock& block,
                                                           const PortConfig& config)
{
    if (block.segmentMode != ModbusReadBlock::LegacyBlock) {
        QVector<ModbusReadBlock> same;
        same.append(block);
        return same;
    }
    QVector<ModbusReadBlock> singles;
    singles.reserve(block.points.size());
    for (int i = 0; i < block.points.size(); ++i) {
        const PointBinding& pt = block.points.at(i);
        ModbusReadBlock s;
        s.slaveAddress = block.slaveAddress;
        s.function = block.function;
        s.role = pt.role;
        s.startChannel = static_cast<quint16>(pt.pointId);
        s.quantity = static_cast<quint16>(effectiveModbusWidth(config, pt));
        s.requestSignalId = pt.signalId;
        s.points.append(pt);
        singles.append(s);
    }
    return singles;
}

bool PortChannel::buildModbusBlockRequest(const ModbusReadBlock& block, bool allowExtendedUnitId,
                                          protocol::ModbusRequest* outRequest)
{
    if (outRequest == nullptr || block.points.isEmpty()) {
        return false;
    }
    const qint64 sigId =
        block.requestSignalId > 0 ? block.requestSignalId : block.points.at(0).signalId;
    if (sigId <= 0) {
        return false;
    }
    protocol::ModbusPoint pt;
    const bool bitFunc = (block.function == protocol::ModbusReadCoils
                          || block.function == protocol::ModbusReadDiscreteInputs);
    if (bitFunc) {
        pt = protocol::ModbusRtuSession::digitalPoint(block.startChannel, sigId);
    } else if (block.role == protocol::RolePower) {
        pt = protocol::ModbusRtuSession::powerPoint(block.startChannel, sigId);
    } else {
        pt = protocol::ModbusRtuSession::analogPoint(block.startChannel, sigId);
    }
    return bindModbusReadByMode(pt, static_cast<protocol::ModbusFunction>(block.function),
                                block.slaveAddress, block.quantity, allowExtendedUnitId, outRequest)
           == protocol::SessionOk;
}

bool PortChannel::applyModbusBlockRead(const ModbusReadBlock& block,
                                       const protocol::ModbusMessage& message)
{
    if (message.signalId == 0) {
        logThrottled(0, name() + QStringLiteral(" 收到与当前请求对不上的应答（会话错误 %1），已丢弃")
                                     .arg(static_cast<int>(message.error)));
        return true;
    }
    if (block.points.isEmpty()) {
        applyModbusRead(message);
        return true;
    }
    if (message.exception) {
        if (block.segmentMode != ModbusReadBlock::LegacyBlock) {
            for (int i = 0; i < block.points.size(); ++i) {
                const PointBinding& pt = block.points.at(i);
                if (pt.signalId <= 0) {
                    continue;
                }
                const QString where = QStringLiteral("功能码 %1，起始 %2，数量 %3")
                                          .arg(block.function)
                                          .arg(block.startChannel)
                                          .arg(block.quantity);
                pointReadFailed(pt, QStringLiteral("装置异常应答，异常码 %1（%2）（%3）")
                                        .arg(message.exceptionCode)
                                        .arg(modbusExceptionName(message.exceptionCode))
                                        .arg(where));
            }
            return true;
        }
        // 仅非法功能码(01)/非法数据地址(02)/非法数据值(03) 为永久性点表寻址错误，需要拆分块读；
        // 从站忙(06)/网关忙(10/11)/设备故障(04) 等瞬态异常保留块读结构，不永久退化为单点轮询。
        const bool permanentException =
            message.exceptionCode == 1 || message.exceptionCode == 2 || message.exceptionCode == 3;
        if (block.points.size() > 1 && permanentException) {
            // 多点块读触发装置异常应答：返回 false 让通道自动降级为逐点轮询，精准隔离异常点。
            logThrottled(0, name() + QStringLiteral(" 块读（功能码 %1，起始 %2，数量 %3）异常码 %4（%5），降级逐点读取")
                                         .arg(block.function)
                                         .arg(block.startChannel)
                                         .arg(block.quantity)
                                         .arg(message.exceptionCode)
                                         .arg(modbusExceptionName(message.exceptionCode)));
            return false;
        }
        if (block.points.size() > 1) {
            logThrottled(0, name() + QStringLiteral(" 块读（功能码 %1，起始 %2，数量 %3）瞬态异常码 %4（%5），保持块读下轮重试")
                                         .arg(block.function)
                                         .arg(block.startChannel)
                                         .arg(block.quantity)
                                         .arg(message.exceptionCode)
                                         .arg(modbusExceptionName(message.exceptionCode)));
            return true;
        }
        const PointBinding& pt = block.points.at(0);
        const QString where = QStringLiteral("点 %1，功能码 %2，地址 %3")
                                  .arg(pt.pointId)
                                  .arg(message.function)
                                  .arg(pt.pointId);
        pointReadFailed(pt, QStringLiteral("装置异常应答，异常码 %1（%2）（%3）")
                                .arg(message.exceptionCode)
                                .arg(modbusExceptionName(message.exceptionCode))
                                .arg(where));
        return true;
    }
    if (message.error != protocol::SessionOk) {
        for (int i = 0; i < block.points.size(); ++i) {
            const PointBinding& pt = block.points.at(i);
            if (pt.signalId <= 0) {
                continue;
            }
            const QString where = QStringLiteral("点 %1，功能码 %2，地址 %3")
                                      .arg(pt.pointId)
                                      .arg(block.function)
                                      .arg(block.startChannel);
            pointReadFailed(pt, QStringLiteral("应答格式不对，会话错误 %1（%2）")
                                    .arg(static_cast<int>(message.error))
                                    .arg(where));
        }
        return true;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool bitFunc = (block.function == protocol::ModbusReadCoils
                          || block.function == protocol::ModbusReadDiscreteInputs);
    std::vector<rtdb::AnalogValue> analogBatch;
    std::vector<rtdb::DigitalValue> digitalBatch;
    std::vector<rtdb::PowerValue> powerBatch;

    if (block.segmentMode == ModbusReadBlock::ModelYc) {
        QVector<bool> validFlags;
        const QVector<double> values = protocol::decodeModbusYcSegment(
            message.registers.constData(), message.registers.size(), block.ycSegment, &validFlags);
        for (int i = 0; i < block.points.size(); ++i) {
            const PointBinding& pt = block.points.at(i);
            if (pt.signalId <= 0) {
                continue;
            }
            if (i >= values.size()) {
                pointReadFailed(pt, QStringLiteral("寄存器段应答点数不足"));
                continue;
            }
            const bool rawValid =
                (i < validFlags.size() ? validFlags.at(i) : true) && std::isfinite(values.at(i));
            const double engVal = rawValid ? applyPointEngineering(pt, values.at(i)) : 0.0;
            if (!rawValid || !std::isfinite(engVal)) {
                pointReadFailed(pt, QStringLiteral("寄存器数值解码无效"));
                continue;
            }
            pointReadOk(pt);
            rtdb::AnalogValue a = rtdb::AnalogValue::empty();
            a.YCSIGNALID = pt.signalId;
            a.REALVALUE = engVal;
            a.STATUS = 0;
            a.CURRENTTIMETAG = now;
            analogBatch.push_back(a);
        }
    } else if (block.segmentMode == ModbusReadBlock::ModelYm) {
        QVector<bool> validFlags;
        const QVector<double> values = protocol::decodeModbusYmSegment(
            message.registers.constData(), message.registers.size(), block.ymSegment, &validFlags);
        for (int i = 0; i < block.points.size(); ++i) {
            const PointBinding& pt = block.points.at(i);
            if (pt.signalId <= 0) {
                continue;
            }
            if (i >= values.size()) {
                pointReadFailed(pt, QStringLiteral("遥脉段应答点数不足"));
                continue;
            }
            const bool rawValid =
                (i < validFlags.size() ? validFlags.at(i) : true) && std::isfinite(values.at(i));
            const double engVal = rawValid ? applyPointEngineering(pt, values.at(i)) : 0.0;
            if (!rawValid || !std::isfinite(engVal)) {
                pointReadFailed(pt, QStringLiteral("遥脉数值解码无效"));
                continue;
            }
            pointReadOk(pt);
            rtdb::PowerValue p = rtdb::PowerValue::empty();
            p.YMSIGNALID = pt.signalId;
            p.REALVALUE = engVal;
            p.STATUS = 0;
            p.CURRENTTIMETAG = now;
            powerBatch.push_back(p);
        }
    } else if (block.segmentMode == ModbusReadBlock::ModelYx) {
        QVector<double> values;
        if (bitFunc) {
            values.reserve(message.coils.size());
            for (int c = 0; c < message.coils.size(); ++c) {
                values.append(message.coils.at(c) ? 1.0 : 0.0);
            }
        } else {
            values = protocol::decodeModbusYxRegisters(
                message.registers.constData(), message.registers.size(), block.yxSegment);
        }
        for (int i = 0; i < block.points.size(); ++i) {
            const PointBinding& pt = block.points.at(i);
            if (pt.signalId <= 0) {
                continue;
            }
            if (i >= values.size()) {
                pointReadFailed(pt, QStringLiteral("遥信段应答点数不足"));
                continue;
            }
            pointReadOk(pt);
            const double val = values.at(i);
            const QHash<qint64, double>::const_iterator last = m_polledDigital.constFind(pt.signalId);
            if (last == m_polledDigital.constEnd() || last.value() != val) {
                rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                dig.YXSIGNALID = pt.signalId;
                dig.REALVALUE = val;
                dig.STATUS = 0;
                dig.CURRENTTIMETAG = now;
                digitalBatch.push_back(dig);
            }
        }
    } else {
        for (int i = 0; i < block.points.size(); ++i) {
            const PointBinding& pt = block.points.at(i);
            const int offset = pt.pointId - static_cast<int>(block.startChannel);
            if (bitFunc) {
                if (offset < 0 || offset >= message.coils.size()) {
                    pointReadFailed(pt, QStringLiteral("线圈/离散量应答长度不足"));
                    continue;
                }
                pointReadOk(pt);
                const double val = message.coils.at(offset) ? 1.0 : 0.0;
                const QHash<qint64, double>::const_iterator last =
                    m_polledDigital.constFind(pt.signalId);
                if (last == m_polledDigital.constEnd() || last.value() != val) {
                    rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                    dig.YXSIGNALID = pt.signalId;
                    dig.REALVALUE = val;
                    dig.STATUS = 0;
                    dig.CURRENTTIMETAG = now;
                    digitalBatch.push_back(dig);
                }
                continue;
            }
            if (pt.role == protocol::RoleDigital) {
                if (offset < 0 || offset >= message.registers.size()) {
                    pointReadFailed(pt, QStringLiteral("寄存器应答长度不足"));
                    continue;
                }
                pointReadOk(pt);
                const double val = message.registers.at(offset) != 0 ? 1.0 : 0.0;
                const QHash<qint64, double>::const_iterator last =
                    m_polledDigital.constFind(pt.signalId);
                if (last == m_polledDigital.constEnd() || last.value() != val) {
                    rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
                    dig.YXSIGNALID = pt.signalId;
                    dig.REALVALUE = val;
                    dig.STATUS = 0;
                    dig.CURRENTTIMETAG = now;
                    digitalBatch.push_back(dig);
                }
                continue;
            }
            const ModbusDataType dtype = effectiveModbusDataType(m_config, pt);
            const int width = modbusRegisterWidth(dtype);
            if (offset < 0 || offset + width > message.registers.size()) {
                pointReadFailed(pt, QStringLiteral("寄存器应答长度不足"));
                continue;
            }
            bool valid = true;
            const double value = protocol::decodeModbusYcValue(
                message.registers.constData() + offset, width, toModbusYcType(dtype),
                effectiveModbusByteOrder(m_config, pt), pt.modbusSignParam, 0, &valid);
            const bool rawValid = valid && std::isfinite(value);
            const double engVal = rawValid ? applyPointEngineering(pt, value) : 0.0;
            if (!rawValid || !std::isfinite(engVal)) {
                pointReadFailed(pt, QStringLiteral("寄存器数值解码无效"));
                continue;
            }
            pointReadOk(pt);
            if (pt.role == protocol::RolePower) {
                rtdb::PowerValue p = rtdb::PowerValue::empty();
                p.YMSIGNALID = pt.signalId;
                p.REALVALUE = engVal;
                p.STATUS = 0;
                p.CURRENTTIMETAG = now;
                powerBatch.push_back(p);
            } else {
                rtdb::AnalogValue a = rtdb::AnalogValue::empty();
                a.YCSIGNALID = pt.signalId;
                a.REALVALUE = engVal;
                a.STATUS = 0;
                a.CURRENTTIMETAG = now;
                analogBatch.push_back(a);
            }
        }
    }
    if (m_sink != nullptr) {
        if (!digitalBatch.empty()) {
            m_sink->writeDigitalBatch(digitalBatch);
            for (std::size_t i = 0; i < digitalBatch.size(); ++i) {
                m_polledDigital.insert(digitalBatch[i].YXSIGNALID, digitalBatch[i].REALVALUE);
            }
        }
        if (!analogBatch.empty()) {
            m_sink->writeAnalogBatch(analogBatch);
        }
        if (!powerBatch.empty()) {
            m_sink->writePowerBatch(powerBatch);
        }
    }
    return true;
}

bool PortChannel::prepareModbusControl(const ControlBinding& binding,
                                       const rtdb::CommandValue& command,
                                       bool allowExtendedUnitId, ModbusControlPlan* outPlan,
                                       bool* outImmediateSuccess)
{
    if (outPlan == nullptr || outImmediateSuccess == nullptr) {
        return false;
    }
    *outPlan = ModbusControlPlan();
    *outImmediateSuccess = false;

    const qint64 ctype = command.CONTROLTYPE;
    const bool isSwitchCmd = (ctype == arp::scada::control_type::SinglePoint
                              || ctype == arp::scada::control_type::DoublePoint
                              || ctype == arp::scada::control_type::ModbusCoil);
    const bool isRegCmd = (ctype == arp::scada::control_type::ModbusRegister
                           || arp::scada::control_type::isSetpoint(ctype)
                           || ctype == arp::scada::control_type::RegulatingStep);

    if (binding.modbusKind == ModbusControlKind::Legacy) {
        const bool isArpSetReg = (binding.targetKind == rtdb::SetpointTargetArpSet) && isRegCmd;
        const bool isCtrlReg =
            (binding.controlType == arp::scada::control_type::ModbusRegister) && isRegCmd;
        if (!isArpSetReg && !isCtrlReg && ctype != arp::scada::control_type::ModbusCoil
            && ctype != arp::scada::control_type::ModbusRegister) {
            return false;
        }
    } else if (binding.modbusKind == ModbusControlKind::Yk) {
        if (!isSwitchCmd && ctype != arp::scada::control_type::ModbusRegister) {
            return false;
        }
    } else if (binding.modbusKind == ModbusControlKind::Ykb) {
        if (!isSwitchCmd && !isRegCmd) {
            return false;
        }
    } else {
        if (!isRegCmd) {
            return false;
        }
    }

    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int controlStep = static_cast<int>(command.controlStep);
    outPlan->ctrlSignalId = ctrlSignalId;
    outPlan->targetKind = static_cast<int>(command.targetKind);
    outPlan->controlStep = controlStep;
    if (controlStep != arp::scada::control_phase::Executing
        && controlStep != arp::scada::control_phase::Idle) {
        *outImmediateSuccess = true;
        return true;
    }

    const int unitAddr =
        binding.deviceAddress >= 0 ? binding.deviceAddress : m_config.slaveAddress;
    const quint8 slave = static_cast<quint8>(unitAddr);
    outPlan->slaveAddress = slave;

    if (binding.modbusKind == ModbusControlKind::Legacy) {
        const int targetPointId = binding.pointIdForOper(command.OPERTYPE);
        protocol::ModbusRequest req;
        protocol::SessionError bound = protocol::SessionRejected;
        if (ctype == arp::scada::control_type::ModbusCoil) {
            QVector<quint8> coils;
            coils.append(command.OPERTYPE == arp::scada::oper_type::Close ? 1 : 0);
            bound = bindModbusWriteCoilsByMode(
                protocol::ModbusRtuSession::controlPoint(targetPointId, 0, ctrlSignalId),
                protocol::ModbusWriteSingleCoil, slave, coils, allowExtendedUnitId, &req);
        } else {
            const double value = hasControlEngineering(binding)
                                     ? reverseControlEngineering(binding, command.SETTINGVALUE)
                                     : command.SETTINGVALUE;
            if (!std::isfinite(value) || value < -32768.0 || value > 65535.0) {
                return true;
            }
            const quint16 raw = value < 0.0
                                    ? static_cast<quint16>(static_cast<qint16>(qRound(value)))
                                    : static_cast<quint16>(qRound(value));
            QVector<quint16> regs;
            regs.append(raw);
            bound = bindModbusWriteRegsByMode(
                protocol::ModbusRtuSession::setpointPoint(targetPointId, 0, ctrlSignalId),
                protocol::ModbusWriteSingleRegister, slave, regs, allowExtendedUnitId, &req);
        }
        if (bound == protocol::SessionOk) {
            outPlan->stage = ModbusControlPlan::StageWrite;
            outPlan->request = req;
        }
        return true;
    }

    QString err;
    if (binding.modbusKind == ModbusControlKind::Yk) {
        quint16 targetAddr = 0;
        quint16 modbusValue = 0;
        if (!protocol::convertModbusYkCommand(binding.ykRule, static_cast<int>(command.OPERTYPE),
                                              &targetAddr, &modbusValue, &err)) {
            logError(name() + QStringLiteral(" 遥控 %1 YK 编码失败：%2")
                                  .arg(static_cast<qlonglong>(ctrlSignalId))
                                  .arg(err));
            return true;
        }
        protocol::ModbusRequest req;
        protocol::SessionError bound = protocol::SessionRejected;
        if (binding.ykRule.functionCode == 5) {
            QVector<quint8> coils;
            coils.append(modbusValue != 0 ? 1 : 0);
            bound = bindModbusWriteCoilsByMode(
                protocol::ModbusRtuSession::controlPoint(targetAddr, 0, ctrlSignalId),
                protocol::ModbusWriteSingleCoil, slave, coils, allowExtendedUnitId, &req);
        } else {
            QVector<quint16> regs;
            regs.append(modbusValue);
            bound = bindModbusWriteRegsByMode(
                protocol::ModbusRtuSession::setpointPoint(targetAddr, 0, ctrlSignalId),
                protocol::ModbusWriteSingleRegister, slave, regs, allowExtendedUnitId, &req);
        }
        if (bound == protocol::SessionOk) {
            outPlan->stage = ModbusControlPlan::StageWrite;
            outPlan->request = req;
        }
        return true;
    }

    if (binding.modbusKind == ModbusControlKind::Ykb) {
        const double directVal = isRegCmd ? command.SETTINGVALUE
                                          : static_cast<double>(command.OPERTYPE);
        quint16 targetAddr = 0;
        quint16 fieldValue = 0;
        if (!protocol::convertModbusYkbCommand(binding.ykbRule, static_cast<int>(command.OPERTYPE),
                                               directVal, &targetAddr, &fieldValue, &err)) {
            logError(name() + QStringLiteral(" 位控 %1 YKB 编码失败：%2")
                                  .arg(static_cast<qlonglong>(ctrlSignalId))
                                  .arg(err));
            return true;
        }
        const quint16 regCount = protocol::modbusBitFieldRegisterCount(binding.ykbRule.bitOffset,
                                                                       binding.ykbRule.bitWidth);
        protocol::ModbusRequest readReq;
        const protocol::SessionError bound = bindModbusReadByMode(
            protocol::ModbusRtuSession::setpointPoint(targetAddr, 0, ctrlSignalId),
            protocol::ModbusReadHoldingRegisters, slave, regCount, allowExtendedUnitId, &readReq);
        if (bound == protocol::SessionOk) {
            outPlan->stage = ModbusControlPlan::StageRmwRead;
            outPlan->request = readReq;
            outPlan->rmwWriteFunction =
                regCount > 1 ? 16 : binding.ykbRule.functionCode;
            outPlan->rmwTargetAddr = targetAddr;
            outPlan->rmwRegCount = regCount;
            outPlan->rmwBitOffset = binding.ykbRule.bitOffset;
            outPlan->rmwBitWidth = binding.ykbRule.bitWidth;
            outPlan->rmwFieldValue = fieldValue;
        }
        return true;
    }

    if (binding.modbusKind == ModbusControlKind::Yt) {
        const double adjusted = reverseControlEngineering(binding, command.SETTINGVALUE);
        QVector<quint16> regs;
        if (!protocol::encodeModbusYtRegisters(binding.ytRule, adjusted, &regs, &err)) {
            logError(name() + QStringLiteral(" 遥调 %1 YT 编码失败：%2")
                                  .arg(static_cast<qlonglong>(ctrlSignalId))
                                  .arg(err));
            return true;
        }
        const protocol::ModbusFunction fn =
            (binding.ytRule.functionCode == 16 || regs.size() > 1)
                ? protocol::ModbusWriteMultipleRegisters
                : protocol::ModbusWriteSingleRegister;
        protocol::ModbusRequest req;
        if (bindModbusWriteRegsByMode(
                protocol::ModbusRtuSession::setpointPoint(binding.ytRule.regAddr, 0, ctrlSignalId),
                fn, slave, regs, allowExtendedUnitId, &req)
            == protocol::SessionOk) {
            outPlan->stage = ModbusControlPlan::StageWrite;
            outPlan->request = req;
        }
        return true;
    }

    // Ytb
    const double adjusted = reverseControlEngineering(binding, command.SETTINGVALUE);
    quint16 fieldValue = 0;
    if (!protocol::convertModbusYtbValue(binding.ytbRule, adjusted, &fieldValue, &err)) {
        logError(name() + QStringLiteral(" 位域遥调 %1 YTB 编码失败：%2")
                              .arg(static_cast<qlonglong>(ctrlSignalId))
                              .arg(err));
        return true;
    }
    const quint16 regCount = protocol::modbusBitFieldRegisterCount(binding.ytbRule.bitOffset,
                                                                   binding.ytbRule.bitWidth);
    protocol::ModbusRequest readReq;
    if (bindModbusReadByMode(
            protocol::ModbusRtuSession::setpointPoint(binding.ytbRule.regAddr, 0, ctrlSignalId),
            protocol::ModbusReadHoldingRegisters, slave, regCount, allowExtendedUnitId, &readReq)
        == protocol::SessionOk) {
        outPlan->stage = ModbusControlPlan::StageRmwRead;
        outPlan->request = readReq;
        outPlan->rmwWriteFunction = regCount > 1 ? 16 : binding.ytbRule.functionCode;
        outPlan->rmwTargetAddr = binding.ytbRule.regAddr;
        outPlan->rmwRegCount = regCount;
        outPlan->rmwBitOffset = binding.ytbRule.bitOffset;
        outPlan->rmwBitWidth = binding.ytbRule.bitWidth;
        outPlan->rmwFieldValue = fieldValue;
    }
    return true;
}

bool PortChannel::completeModbusRmwPlan(const protocol::ModbusMessage& readReply,
                                        bool allowExtendedUnitId, ModbusControlPlan* plan)
{
    if (plan == nullptr || plan->stage != ModbusControlPlan::StageRmwRead) {
        return false;
    }
    if (readReply.error != protocol::SessionOk || readReply.exception) {
        return false;
    }
    const quint16 needRegs =
        protocol::modbusBitFieldRegisterCount(plan->rmwBitOffset, plan->rmwBitWidth);
    if (readReply.registers.size() < static_cast<int>(needRegs)) {
        return false;
    }
    QVector<quint16> regs = readReply.registers.mid(0, needRegs);
    protocol::applyModbusRegisterBitField(&regs, plan->rmwBitOffset, plan->rmwBitWidth,
                                          plan->rmwFieldValue);
    const protocol::ModbusFunction fn =
        (plan->rmwWriteFunction == 16 || regs.size() > 1)
            ? protocol::ModbusWriteMultipleRegisters
            : protocol::ModbusWriteSingleRegister;
    protocol::ModbusRequest writeReq;
    if (bindModbusWriteRegsByMode(
            protocol::ModbusRtuSession::setpointPoint(plan->rmwTargetAddr, 0, plan->ctrlSignalId),
            fn, plan->slaveAddress, regs, allowExtendedUnitId, &writeReq)
        != protocol::SessionOk) {
        return false;
    }
    plan->stage = ModbusControlPlan::StageWrite;
    plan->request = writeReq;
    return true;
}

int PortChannel::effectiveModbusCsPeriodMs(const PortConfig& config)
{
    if (config.modbusCsPeriodSec == 0) {
        return 0;
    }
    if (config.modbusCsPeriodSec > 0) {
        return config.modbusCsPeriodSec * 1000;
    }
    if (config.iec104.csPeriodSec == 0) {
        return 0;
    }
    if (config.iec104.csPeriodSec > 0) {
        return config.iec104.csPeriodSec * 1000;
    }
    return 300000;
}

bool PortChannel::buildModbusTimeSyncRequest(quint8 slaveAddress,
                                             const protocol::ModbusTimeSyncRule& rule,
                                             const QDateTime& nowLocal, bool allowExtendedUnitId,
                                             protocol::ModbusRequest* outRequest)
{
    if (outRequest == nullptr || !rule.enabled) {
        return false;
    }
    QVector<quint16> regs;
    if (!protocol::encodeModbusTimeSyncRegisters(rule, nowLocal, &regs)) {
        return false;
    }
    return bindModbusWriteRegsByMode(
               protocol::ModbusRtuSession::setpointPoint(rule.regAddr, 0, kModbusTimeSyncSignalId),
               protocol::ModbusWriteMultipleRegisters, slaveAddress, regs, allowExtendedUnitId,
               outRequest)
           == protocol::SessionOk;
}

void PortChannel::onDriverSideChanged(int netSide, bool up)
{
    logInfo(name() + QStringLiteral(" 网%1 ").arg(sideName(netSide)) +
            (up ? QStringLiteral("连上") : QStringLiteral("断开")));
}

void PortChannel::onDriverSessionError(int error)
{
    logError(name() + QStringLiteral(" 会话错误 %1").arg(error));
}

void PortChannel::onDriverTransportError(int netSide, const QString& text)
{
    logError(name() + QStringLiteral(" 网%1 传输错误：%2").arg(sideName(netSide)).arg(text));
}

void PortChannel::onDriverTransportDisconnected()
{
    m_scheduler.clearLastAutoSent();
    invalidatePoints(QStringLiteral("通讯中断"));
    // 所有侧都断开后会话已经不能用，丢弃并在传输重连后用新会话开始。
    scheduleRebuild();
}

void PortChannel::onDriverYxWrites(const QVector<protocol::YxFieldWrite>& writes)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (int i = 0; i < writes.size(); ++i) {
        const protocol::YxFieldWrite& write = writes.at(i);
        writeStatusYxIfChanged(write.yxSignalId, write.realValue, write.status, now);
        if (m_config.extraBindings.isEmpty() || write.sourceColumn == nullptr) {
            continue;
        }
        for (int b = 0; b < m_config.extraBindings.size(); ++b) {
            const protocol::DualNetBinding& extra = m_config.extraBindings.at(b);
            qint64 mirrorId = 0;
            if (std::strcmp(write.sourceColumn, "AYXID") == 0) {
                mirrorId = extra.aYxId;
            } else if (std::strcmp(write.sourceColumn, "BYXID") == 0) {
                mirrorId = extra.bYxId;
            } else if (std::strcmp(write.sourceColumn, "ACHANNELUSINGYXID") == 0) {
                mirrorId = extra.aChannelUsingYxId;
            } else if (std::strcmp(write.sourceColumn, "BCHANNELUSINGYXID") == 0) {
                mirrorId = extra.bChannelUsingYxId;
            } else if (std::strcmp(write.sourceColumn, "CARD1YXID") == 0) {
                mirrorId = extra.card1YxId;
            } else if (std::strcmp(write.sourceColumn, "CARD2YXID") == 0) {
                mirrorId = extra.card2YxId;
            }
            if (mirrorId > 0 && mirrorId != write.yxSignalId) {
                writeStatusYxIfChanged(mirrorId, write.realValue, write.status, now);
            }
        }
    }
}

}  // namespace front
}  // namespace arp
