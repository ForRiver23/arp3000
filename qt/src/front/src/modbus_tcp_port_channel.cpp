#include "arp/front/modbus_tcp_port_channel.h"

#include "arp/scada/records.h"
#include "arp/front/modbus_tcp_front_driver.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"

#include <QtCore/QDateTime>

#include <cmath>

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;
// 写命令超时的检查间隔（毫秒）。
const int kControlTickMs = 100;

qint64 slaveBackoffDelayMs(int failCount)
{
    if (failCount <= 1) {
        return 2000;
    }
    if (failCount == 2) {
        return 4000;
    }
    if (failCount == 3) {
        return 8000;
    }
    return 15000;
}

}  // namespace

ModbusTcpPortChannel::ModbusTcpPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_modbus(nullptr)
    , m_modbusDriver(nullptr)
    , m_pollTimer()
    , m_controlTimer()
    , m_chainTimer()
    , m_blocks()
    , m_timeSyncUnits()
    , m_pendingTimeSync()
    , m_timeSyncInFlight(false)
    , m_activeTimeSyncSlave(-1)
    , m_lastTimeSyncMs(0)
    , m_distinctSlaveCount(0)
    , m_failedSlaves()
    , m_slaveBackoff()
    , m_nextBlock(0)
    , m_roundRemaining(0)
    , m_activeBlockIndex(-1)
    , m_activeBlock()
    , m_pending()
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
    m_chainTimer.setSingleShot(true);
    connect(&m_chainTimer, SIGNAL(timeout()), this, SLOT(pollNextBlock()));
    m_blocks = buildModbusReadBlocks(portConfig());
    for (int i = 0; i < portConfig().modbusUnits.size(); ++i) {
        const ModbusUnitRuntime& mu = portConfig().modbusUnits.at(i);
        if (mu.model.timeSync.enabled) {
            m_timeSyncUnits.append(mu);
        }
    }
    QSet<int> slaves;
    for (int i = 0; i < m_blocks.size(); ++i) {
        slaves.insert(static_cast<int>(m_blocks.at(i).slaveAddress));
    }
    for (int i = 0; i < m_timeSyncUnits.size(); ++i) {
        const ModbusUnitRuntime& mu = m_timeSyncUnits.at(i);
        const int s = mu.slaveAddress >= 0 ? mu.slaveAddress : portConfig().slaveAddress;
        if (s >= 0) {
            slaves.insert(s);
        }
    }
    for (int i = 0; i < portConfig().controls.size(); ++i) {
        const ControlBinding& cb = portConfig().controls.at(i);
        const int s = cb.deviceAddress >= 0 ? cb.deviceAddress : portConfig().slaveAddress;
        if (s >= 0) {
            slaves.insert(s);
        }
    }
    m_distinctSlaveCount = slaves.size();
}

ModbusTcpPortChannel::~ModbusTcpPortChannel()
{
    destroySession();
}

bool ModbusTcpPortChannel::buildSession()
{
    // 重建会话时把还没等来应答或仍在排队的写命令报回：没发出的一定没执行（拒绝），已发出的状态不明（超时）。
    if (m_pending.active) {
        finishControl(m_pending.sent ? arp::scada::control_result::Timeout
                                     : arp::scada::control_result::Rejected);
    }
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = 502;
    name.protocolName = QString::fromLatin1("Modbus TCP");
    name.realProtocolId = QString::fromLatin1("MODBUS-TCP");
    name.tagInfo = QString::fromLatin1("TCP");

    m_modbus = new protocol::ModbusTcpSession(name);
    m_modbus->setCommPort(portConfig().port);
    // 应答超时与重发次数：以前没设，一直是会话缺省的 15 秒（用户 2026-11-23「修modebus」）。
    m_modbus->setTimeoutConfig(portConfig().timeout);
    if (dualRequested()) {
        m_modbus->setDualNet(portConfig().binding);
    }
    if (m_distinctSlaveCount > 1) {
        m_modbus->setMultiSlaveBus(true);
    }
    m_modbusDriver = new ModbusTcpFrontDriver(m_modbus, transport(protocol::NetSideA),
                                              transport(protocol::NetSideB), this);
    m_driver = m_modbusDriver;
    connect(m_modbusDriver, SIGNAL(messageReceived(arp::protocol::ModbusMessage)), this,
            SLOT(onMessage(arp::protocol::ModbusMessage)));

    const int pollMs = portConfig().port.POLLINGINTV;
    m_pollTimer.setInterval(pollMs > 0 ? pollMs : kDefaultPollMs);
    m_pollTimer.start();
    m_controlTimer.start();
    // 跨会话重建保留 m_blocks 与轮询游标 m_nextBlock，防止单台从站异常导致后续从站永久饿死。
    m_roundRemaining = 0;
    m_pendingTimeSync.clear();
    m_timeSyncInFlight = false;
    m_activeTimeSyncSlave = -1;
    m_failedSlaves.clear();
    m_slaveBackoff.clear();
    m_activeBlockIndex = -1;
    m_activeBlock = ModbusReadBlock();
    m_pending = PendingControl();
    return true;
}

bool ModbusTcpPortChannel::handleLinkTimeout()
{
    if (m_distinctSlaveCount <= 1 || m_modbus == nullptr || m_modbusDriver == nullptr) {
        return false;
    }
    int slave = -1;
    if (m_activeBlockIndex >= 0 && !m_activeBlock.points.isEmpty()) {
        slave = static_cast<int>(m_activeBlock.slaveAddress);
        m_activeBlockIndex = -1;
    } else if (m_timeSyncInFlight && m_activeTimeSyncSlave >= 0) {
        slave = m_activeTimeSyncSlave;
        m_timeSyncInFlight = false;
        m_activeTimeSyncSlave = -1;
    } else if (m_pending.active && m_pending.sent) {
        slave = static_cast<int>(m_pending.plan.slaveAddress);
        finishControl(arp::scada::control_result::Timeout);
    } else {
        return false;
    }
    m_failedSlaves.insert(slave);
    SlaveBackoff& backoff = m_slaveBackoff[slave];
    backoff.failCount += 1;
    backoff.nextRetryMonoMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs())
                              + slaveBackoffDelayMs(backoff.failCount);
    if (m_failedSlaves.size() < m_distinctSlaveCount) {
        invalidateDevicePoints(slave, QStringLiteral("装置无应答"));
        m_modbus->clearSlaveTimeout();
        if (!m_pending.active && controlScheduler().totalQueuedCount() > 0) {
            scheduleControlPump();
        } else if (m_roundRemaining > 0 || !m_pendingTimeSync.isEmpty()) {
            scheduleNextPoll();
        }
        return true;
    }
    // 整轮全部从站均无应答：若双网备侧在线则切往备网重探，否则交由父类执行整口超时重建。
    m_failedSlaves.clear();
    m_slaveBackoff.clear();
    if (m_modbusDriver->failoverOnBusTimeout()) {
        if (m_roundRemaining > 0 || !m_pendingTimeSync.isEmpty()) {
            scheduleNextPoll();
        }
        return true;
    }
    return false;
}

void ModbusTcpPortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    m_chainTimer.stop();
    delete m_modbus;
    m_modbus = nullptr;
    m_modbusDriver = nullptr;
}

void ModbusTcpPortChannel::scheduleNextPoll()
{
    const int frameIntv = portConfig().modbusFrameIntervalMs;
    if (frameIntv > 0) {
        m_chainTimer.start(frameIntv);
    } else {
        QTimer::singleShot(0, this, SLOT(pollNextBlock()));
    }
}

void ModbusTcpPortChannel::enqueueTimeSyncIfDue()
{
    if (m_timeSyncUnits.isEmpty() || m_modbus == nullptr
        || m_modbus->linkState() != protocol::LinkStateUp) {
        return;
    }
    const int periodMs = effectiveModbusCsPeriodMs(portConfig());
    if (periodMs <= 0) {
        return;
    }
    const qint64 nowMs = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (m_lastTimeSyncMs != 0 && nowMs - m_lastTimeSyncMs < periodMs) {
        return;
    }
    m_lastTimeSyncMs = nowMs;
    for (int i = 0; i < m_timeSyncUnits.size(); ++i) {
        if (!m_pendingTimeSync.contains(i)) {
            m_pendingTimeSync.append(i);
        }
    }
}

bool ModbusTcpPortChannel::trySendTimeSync()
{
    if (m_pendingTimeSync.isEmpty() || m_timeSyncInFlight || m_modbusDriver == nullptr
        || m_modbus == nullptr || m_modbus->hasOutstanding()) {
        return false;
    }
    const int unitIdx = m_pendingTimeSync.takeFirst();
    if (unitIdx < 0 || unitIdx >= m_timeSyncUnits.size()) {
        return false;
    }
    const ModbusUnitRuntime& mu = m_timeSyncUnits.at(unitIdx);
    const quint8 slave =
        static_cast<quint8>(mu.slaveAddress >= 0 ? mu.slaveAddress : portConfig().slaveAddress);
    protocol::ModbusRequest req;
    if (!buildModbusTimeSyncRequest(slave, mu.model.timeSync, QDateTime::currentDateTime(), true,
                                    &req)) {
        return false;
    }
    if (m_modbusDriver->sendRequest(req)) {
        m_timeSyncInFlight = true;
        m_activeTimeSyncSlave = static_cast<int>(slave);
        return true;
    }
    return false;
}

void ModbusTcpPortChannel::trySendControl()
{
    if (!m_pending.active || m_pending.sent || m_modbusDriver == nullptr || m_modbus == nullptr) {
        return;
    }
    if (m_modbus->linkState() == protocol::LinkStateTimeout) {
        return;
    }
    if (m_modbus->hasOutstanding()) {
        return;
    }
    if (!m_modbusDriver->sendRequest(m_pending.plan.request)) {
        m_modbus->cancelUnsent();
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    m_pending.sent = true;
}

void ModbusTcpPortChannel::onPollTimer()
{
    if (m_modbusDriver == nullptr || (m_blocks.isEmpty() && m_timeSyncUnits.isEmpty())) {
        return;
    }
    enqueueTimeSyncIfDue();
    // 每个 POLLINGINTV 周期开启新一轮全块扫描；若上一轮尚未扫完，则维持剩余块数继续推进。
    if (m_roundRemaining <= 0 && !m_blocks.isEmpty()) {
        m_roundRemaining = m_blocks.size();
    }
    pollNextBlock();
}

void ModbusTcpPortChannel::pollNextBlock()
{
    pollNextBlockInternal(true);
}

void ModbusTcpPortChannel::pollNextBlockInternal(bool allowControlYield)
{
    if (m_modbusDriver == nullptr || m_modbus == nullptr || m_modbus->hasOutstanding()) {
        return;
    }
    // 排队的写命令优先发出，避免高频率轮询抢占遥控/遥调。
    if (m_pending.active && !m_pending.sent) {
        trySendControl();
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (allowControlYield && !m_pending.active && controlScheduler().totalQueuedCount() > 0
        && !controlScheduler().shouldYieldToPoll(isPollDueForScheduler(), nowMono)) {
        scheduleControlPump();
        return;
    }
    if (!m_modbusDriver->sideOpen(protocol::NetSideA)
        && !m_modbusDriver->sideOpen(protocol::NetSideB)) {
        return;
    }
    if (trySendTimeSync()) {
        return;
    }
    if (m_blocks.isEmpty() || m_roundRemaining <= 0) {
        return;
    }
    // 跳过处于离线退避期内的从站块，防止单机掉线长期阻塞同口其余健康装置与控制通道。
    int chosenIdx = -1;
    while (m_roundRemaining > 0) {
        const int idx = m_nextBlock % m_blocks.size();
        ++m_nextBlock;
        --m_roundRemaining;
        const int slave = static_cast<int>(m_blocks.at(idx).slaveAddress);
        const QHash<int, SlaveBackoff>::const_iterator bIt = m_slaveBackoff.constFind(slave);
        if (m_distinctSlaveCount > 1 && bIt != m_slaveBackoff.constEnd()
            && nowMono < bIt.value().nextRetryMonoMs) {
            continue;
        }
        chosenIdx = idx;
        break;
    }
    if (chosenIdx < 0) {
        if (!m_pending.active && controlScheduler().totalQueuedCount() > 0) {
            scheduleControlPump();
        }
        return;
    }
    const ModbusReadBlock& blk = m_blocks.at(chosenIdx);

    protocol::ModbusRequest request;
    if (buildModbusBlockRequest(blk, true, &request) && m_modbusDriver->sendRequest(request)) {
        m_activeBlockIndex = chosenIdx;
        m_activeBlock = blk;
        notePollForScheduler();
    }
}

bool ModbusTcpPortChannel::isPollDueForScheduler() const
{
    return !m_blocks.isEmpty() && m_roundRemaining > 0 && m_modbusDriver != nullptr
           && (m_modbusDriver->sideOpen(protocol::NetSideA)
               || m_modbusDriver->sideOpen(protocol::NetSideB));
}

void ModbusTcpPortChannel::runScheduledPoll()
{
    pollNextBlockInternal(false);
}

bool ModbusTcpPortChannel::supportsCommand(const ControlBinding& binding,
                                           const rtdb::CommandValue& command) const
{
    if (m_modbusDriver == nullptr) {
        return false;
    }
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
        return isArpSetReg || isCtrlReg || ctype == arp::scada::control_type::ModbusCoil
               || ctype == arp::scada::control_type::ModbusRegister;
    }
    if (binding.modbusKind == ModbusControlKind::Yk) {
        return isSwitchCmd || ctype == arp::scada::control_type::ModbusRegister;
    }
    if (binding.modbusKind == ModbusControlKind::Ykb) {
        return isSwitchCmd || isRegCmd;
    }
    return isRegCmd;
}

bool ModbusTcpPortChannel::isControlBusy() const
{
    return m_pending.active;
}

bool ModbusTcpPortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    if (m_modbusDriver == nullptr || m_pending.active) {
        return false;
    }
    ModbusControlPlan plan;
    bool immediateSuccess = false;
    if (!prepareModbusControl(item.binding, item.command, true, &plan, &immediateSuccess)) {
        return false;
    }
    if (immediateSuccess) {
        completeActiveControl(arp::scada::control_result::Success);
        return true;
    }
    if (plan.stage == ModbusControlPlan::StageNone) {
        return false;
    }
    if (plan.stage == ModbusControlPlan::StageRmwRead) {
        const ControlKey owner(plan.targetKind, plan.ctrlSignalId);
        if (!scheduler().tryLockRegisterRange(plan.slaveAddress, plan.rmwTargetAddr,
                                              plan.rmwRegCount, owner)) {
            return false;
        }
    }
    m_pending.active = true;
    m_pending.sent = false;
    m_pending.plan = plan;
    m_pending.deadlineMs =
        static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) + portConfig().controlTimeoutMs;
    trySendControl();
    return true;
}

void ModbusTcpPortChannel::onControlTimer()
{
    if (m_pending.active
        && static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) >= m_pending.deadlineMs) {
        // 遥控已判超时，必须撤销底层会话的重发挂起，避免超时后仍继续向现场重发写命令。
        if (m_pending.sent && m_modbus != nullptr) {
            m_modbus->cancelOutstanding();
        }
        finishControl(arp::scada::control_result::Timeout);
        return;
    }
    if (m_pending.active && !m_pending.sent) {
        trySendControl();
    }
}

void ModbusTcpPortChannel::finishControl(int result)
{
    m_pending = PendingControl();
    completeActiveControl(result);
    if (m_roundRemaining > 0 && controlScheduler().totalQueuedCount() == 0) {
        scheduleNextPoll();
    }
}

void ModbusTcpPortChannel::onMessage(const protocol::ModbusMessage& message)
{
    // 当前在途轮询应答收完后立即发出排队的写命令或驱动控制调度器出队。
    QTimer::singleShot(0, this, SLOT(trySendControl()));
    const bool isControl =
        message.role == protocol::RoleCommand || message.role == protocol::RoleSetpoint;
    if (isControl) {
        if (message.signalId == kModbusTimeSyncSignalId) {
            if (m_activeTimeSyncSlave >= 0 && message.error == protocol::SessionOk
                && !message.exception) {
                m_failedSlaves.remove(m_activeTimeSyncSlave);
                m_slaveBackoff.remove(m_activeTimeSyncSlave);
                markDeviceOnline(m_activeTimeSyncSlave);
            }
            m_timeSyncInFlight = false;
            m_activeTimeSyncSlave = -1;
            if (!m_pending.active && controlScheduler().totalQueuedCount() > 0) {
                scheduleControlPump();
            } else if ((m_roundRemaining > 0 || !m_pendingTimeSync.isEmpty())
                       && !(m_pending.active && !m_pending.sent)) {
                scheduleNextPoll();
            }
            return;
        }
        if (m_pending.active && message.signalId == m_pending.plan.ctrlSignalId) {
            if (m_pending.plan.stage == ModbusControlPlan::StageRmwRead) {
                if (!completeModbusRmwPlan(message, true, &m_pending.plan)) {
                    finishControl(arp::scada::control_result::Rejected);
                    return;
                }
                m_pending.sent = false;
                trySendControl();
                return;
            }
            const bool ok = message.error == protocol::SessionOk && !message.exception;
            finishControl(ok ? arp::scada::control_result::Success
                             : arp::scada::control_result::Rejected);
        }
        return;
    }
    const int idx = m_activeBlockIndex;
    const ModbusReadBlock blk = m_activeBlock;
    if (message.signalId != 0) {
        m_activeBlockIndex = -1;
        m_failedSlaves.remove(static_cast<int>(blk.slaveAddress));
        m_slaveBackoff.remove(static_cast<int>(blk.slaveAddress));
        markDeviceOnline(static_cast<int>(blk.slaveAddress));
    }
    if (!applyModbusBlockRead(blk, message)) {
        if (idx >= 0 && idx < m_blocks.size() && m_blocks.at(idx).points.size() > 1) {
            const QVector<ModbusReadBlock> singles =
                splitModbusReadBlock(m_blocks.at(idx), portConfig());
            m_blocks.remove(idx);
            for (int s = 0; s < singles.size(); ++s) {
                m_blocks.insert(idx + s, singles.at(s));
            }
            m_nextBlock = idx;
            m_roundRemaining += singles.size();
        }
    }
    if (!m_pending.active && controlScheduler().totalQueuedCount() > 0) {
        scheduleControlPump();
        return;
    }
    if (m_roundRemaining <= 0) {
        enqueueTimeSyncIfDue();
    }
    if ((m_roundRemaining > 0 || !m_pendingTimeSync.isEmpty())
        && !(m_pending.active && !m_pending.sent)) {
        scheduleNextPoll();
    }
}

}  // namespace front
}  // namespace arp
