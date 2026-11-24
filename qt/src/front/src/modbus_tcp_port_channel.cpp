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
    , m_nextPoint(0)
    , m_pending()
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
}

ModbusTcpPortChannel::~ModbusTcpPortChannel()
{
    destroySession();
}

bool ModbusTcpPortChannel::buildSession()
{
    // 重建会话时把还没等来应答的写命令报超时，免得上层等满整个控制超时。
    if (m_pending.active) {
        finishControl(arp::scada::control_result::Timeout);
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
    // Modbus TCP 只用 A 侧，双网不在本通道范围内。
    m_modbusDriver = new ModbusTcpFrontDriver(m_modbus, transport(protocol::NetSideA), nullptr, this);
    m_driver = m_modbusDriver;
    connect(m_modbusDriver, SIGNAL(messageReceived(arp::protocol::ModbusMessage)), this,
            SLOT(onMessage(arp::protocol::ModbusMessage)));

    const int pollMs = portConfig().port.POLLINGINTV;
    m_pollTimer.setInterval(pollMs > 0 ? pollMs : kDefaultPollMs);
    m_pollTimer.start();
    m_controlTimer.start();
    m_pending = PendingControl();
    return true;
}

void ModbusTcpPortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    delete m_modbus;
    m_modbus = nullptr;
    m_modbusDriver = nullptr;
}

void ModbusTcpPortChannel::onPollTimer()
{
    const QVector<PointBinding>& points = portConfig().points;
    if (m_modbusDriver == nullptr || points.isEmpty() || m_modbus->hasOutstanding()) {
        return;
    }
    if (!m_modbusDriver->sideOpen(protocol::NetSideA)) {
        return;
    }
    const PointBinding& point = points.at(m_nextPoint % points.size());
    ++m_nextPoint;

    const int unitAddr = point.deviceAddress >= 0 ? point.deviceAddress : portConfig().slaveAddress;
    const quint8 slave = static_cast<quint8>(unitAddr);
    protocol::ModbusRequest request;
    protocol::SessionError bound = protocol::SessionRejected;
    if (point.role == protocol::RoleDigital) {
        bound = protocol::ModbusTcpSession::bindRead(
            protocol::ModbusRtuSession::digitalPoint(point.pointId, point.signalId),
            protocol::ModbusReadDiscreteInputs, slave, 1, &request);
    } else if (point.role == protocol::RolePower) {
        bound = protocol::ModbusTcpSession::bindRead(
            protocol::ModbusRtuSession::powerPoint(point.pointId, point.signalId),
            protocol::ModbusReadHoldingRegisters, slave, 1, &request);
    } else {
        bound = protocol::ModbusTcpSession::bindRead(
            protocol::ModbusRtuSession::analogPoint(point.pointId, point.signalId),
            protocol::ModbusReadHoldingRegisters, slave, 1, &request);
    }
    if (bound == protocol::SessionOk) {
        m_modbusDriver->sendRequest(request);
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
    if (m_pending.active || m_modbus->hasOutstanding()) {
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
    if (bound != protocol::SessionOk || !m_modbusDriver->sendRequest(request)) {
        reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
        return true;
    }
    m_pending.active = true;
    m_pending.ctrlSignalId = ctrlSignalId;
    m_pending.controlStep = controlStep;
    m_pending.deadlineMs = QDateTime::currentMSecsSinceEpoch() + portConfig().controlTimeoutMs;
    return true;
}

void ModbusTcpPortChannel::onControlTimer()
{
    if (m_pending.active && QDateTime::currentMSecsSinceEpoch() >= m_pending.deadlineMs) {
        // 遥控已判超时，必须撤销底层会话的重发挂起，避免超时后仍继续向现场重发写命令。
        if (m_modbus != nullptr) {
            m_modbus->cancelOutstanding();
        }
        finishControl(arp::scada::control_result::Timeout);
    }
}

void ModbusTcpPortChannel::finishControl(int result)
{
    m_pending.active = false;
    reportControl(m_pending.ctrlSignalId, m_pending.controlStep, result);
}

void ModbusTcpPortChannel::onMessage(const protocol::ModbusMessage& message)
{
    const bool isControl = message.role == protocol::RoleCommand || message.role == protocol::RoleSetpoint;
    if (isControl) {
        if (m_pending.active && message.signalId == m_pending.ctrlSignalId) {
            const bool ok = message.error == protocol::SessionOk && !message.exception;
            finishControl(ok ? arp::scada::control_result::Success : arp::scada::control_result::Rejected);
        }
        return;
    }
    applyModbusRead(message);
}

}  // namespace front
}  // namespace arp
