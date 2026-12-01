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

}  // namespace

ModbusTcpPortChannel::ModbusTcpPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_modbus(nullptr)
    , m_modbusDriver(nullptr)
    , m_pollTimer()
    , m_controlTimer()
    , m_blocks()
    , m_distinctSlaveCount(0)
    , m_failedSlaves()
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
    m_blocks = buildModbusReadBlocks(portConfig());
    QSet<int> slaves;
    for (int i = 0; i < m_blocks.size(); ++i) {
        slaves.insert(static_cast<int>(m_blocks.at(i).slaveAddress));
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
    m_failedSlaves.clear();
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
    if (m_activeBlockIndex < 0 || m_activeBlock.points.isEmpty()) {
        return false;
    }
    const int slave = static_cast<int>(m_activeBlock.slaveAddress);
    m_activeBlockIndex = -1;
    m_failedSlaves.insert(slave);
    if (m_failedSlaves.size() < m_distinctSlaveCount) {
        invalidateDevicePoints(slave, QStringLiteral("装置无应答"));
        m_modbus->clearSlaveTimeout();
        if (m_roundRemaining > 0) {
            QTimer::singleShot(0, this, SLOT(pollNextBlock()));
        }
        return true;
    }
    // 整轮全部从站均无应答：若双网备侧在线则切往备网重探，否则交由父类执行整口超时重建。
    m_failedSlaves.clear();
    if (m_modbusDriver->failoverOnBusTimeout()) {
        if (m_roundRemaining > 0) {
            QTimer::singleShot(0, this, SLOT(pollNextBlock()));
        }
        return true;
    }
    return false;
}

void ModbusTcpPortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    delete m_modbus;
    m_modbus = nullptr;
    m_modbusDriver = nullptr;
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
    if (!m_modbusDriver->sendRequest(m_pending.request)) {
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    m_pending.sent = true;
}

void ModbusTcpPortChannel::onPollTimer()
{
    if (m_modbusDriver == nullptr || m_blocks.isEmpty()) {
        return;
    }
    // 每个 POLLINGINTV 周期开启新一轮全块扫描；若上一轮尚未扫完，则维持剩余块数继续推进。
    if (m_roundRemaining <= 0) {
        m_roundRemaining = m_blocks.size();
    }
    pollNextBlock();
}

void ModbusTcpPortChannel::pollNextBlock()
{
    if (m_modbusDriver == nullptr || m_blocks.isEmpty() || m_modbus == nullptr
        || m_modbus->hasOutstanding()) {
        return;
    }
    // 排队的写命令优先发出，避免高频率轮询抢占遥控/遥调。
    if (m_pending.active && !m_pending.sent) {
        trySendControl();
        return;
    }
    if (!m_modbusDriver->sideOpen(protocol::NetSideA)
        && !m_modbusDriver->sideOpen(protocol::NetSideB)) {
        return;
    }
    if (m_roundRemaining <= 0) {
        return;
    }
    const int blkIdx = m_nextBlock % m_blocks.size();
    ++m_nextBlock;
    --m_roundRemaining;
    const ModbusReadBlock& blk = m_blocks.at(blkIdx);
    const PointBinding& first = blk.points.at(0);

    protocol::ModbusRequest request;
    protocol::ModbusPoint pt;
    if (blk.role == protocol::RoleDigital) {
        pt = protocol::ModbusRtuSession::digitalPoint(blk.startChannel, first.signalId);
    } else if (blk.role == protocol::RolePower) {
        pt = protocol::ModbusRtuSession::powerPoint(blk.startChannel, first.signalId);
    } else {
        pt = protocol::ModbusRtuSession::analogPoint(blk.startChannel, first.signalId);
    }
    const protocol::SessionError bound = protocol::ModbusTcpSession::bindRead(
        pt, static_cast<protocol::ModbusFunction>(blk.function), blk.slaveAddress, blk.quantity,
        &request);
    if (bound == protocol::SessionOk && m_modbusDriver->sendRequest(request)) {
        m_activeBlockIndex = blkIdx;
        m_activeBlock = blk;
    }
}

bool ModbusTcpPortChannel::handleCommand(const ControlBinding& binding,
                                         const rtdb::CommandValue& command)
{
    if (m_modbusDriver == nullptr) {
        return false;
    }
    const bool writeCoil = command.CONTROLTYPE == arp::scada::control_type::ModbusCoil;
    const bool writeRegister = command.CONTROLTYPE == arp::scada::control_type::ModbusRegister;
    if (!writeCoil && !writeRegister) {
        return false;
    }
    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int controlStep = static_cast<int>(command.controlStep);
    if (controlStep != arp::scada::control_phase::Executing
        && controlStep != arp::scada::control_phase::Idle) {
        reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Success);
        return true;
    }
    if (m_pending.active) {
        reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
        return true;
    }

    const int unitAddr =
        binding.deviceAddress >= 0 ? binding.deviceAddress : portConfig().slaveAddress;
    const quint8 slave = static_cast<quint8>(unitAddr);
    const int targetPointId = binding.pointIdForOper(command.OPERTYPE);
    protocol::ModbusRequest request;
    protocol::SessionError bound = protocol::SessionRejected;
    if (writeCoil) {
        QVector<quint8> coils;
        coils.append(command.OPERTYPE == arp::scada::oper_type::Close ? 1 : 0);
        bound = protocol::ModbusTcpSession::bindWriteCoils(
            protocol::ModbusRtuSession::controlPoint(targetPointId, 0, ctrlSignalId),
            protocol::ModbusWriteSingleCoil, slave, coils, &request);
    } else {
        const double value = command.SETTINGVALUE;
        if (!std::isfinite(value) || value < -32768.0 || value > 65535.0) {
            reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
            return true;
        }
        const quint16 raw = value < 0.0
                                ? static_cast<quint16>(static_cast<qint16>(qRound(value)))
                                : static_cast<quint16>(qRound(value));
        QVector<quint16> registers;
        registers.append(raw);
        bound = protocol::ModbusTcpSession::bindWriteRegisters(
            protocol::ModbusRtuSession::setpointPoint(targetPointId, 0, ctrlSignalId),
            protocol::ModbusWriteSingleRegister, slave, registers, &request);
    }
    if (bound != protocol::SessionOk) {
        reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
        return true;
    }
    m_pending.active = true;
    m_pending.sent = false;
    m_pending.request = request;
    m_pending.ctrlSignalId = ctrlSignalId;
    m_pending.controlStep = controlStep;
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
    m_pending.active = false;
    m_pending.sent = false;
    reportControl(m_pending.ctrlSignalId, m_pending.controlStep, result);
}

void ModbusTcpPortChannel::onMessage(const protocol::ModbusMessage& message)
{
    // 当前在途轮询应答收完后立即发出排队的写命令。
    QTimer::singleShot(0, this, SLOT(trySendControl()));
    const bool isControl = message.role == protocol::RoleCommand || message.role == protocol::RoleSetpoint;
    if (isControl) {
        if (m_pending.active && message.signalId == m_pending.ctrlSignalId) {
            const bool ok = message.error == protocol::SessionOk && !message.exception;
            finishControl(ok ? arp::scada::control_result::Success : arp::scada::control_result::Rejected);
        }
        return;
    }
    const int idx = m_activeBlockIndex;
    const ModbusReadBlock blk = m_activeBlock;
    if (message.signalId != 0) {
        m_activeBlockIndex = -1;
        m_failedSlaves.remove(static_cast<int>(blk.slaveAddress));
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
    if (m_roundRemaining > 0 && !(m_pending.active && !m_pending.sent)) {
        // 本轮内收到应答立即链式发下一块，消除多块/多装置下每块死等一个 POLLINGINTV 的退化。
        QTimer::singleShot(0, this, SLOT(pollNextBlock()));
    }
}

}  // namespace front
}  // namespace arp
