#include "arp/front/modbus_rtu_port_channel.h"

#include "arp/scada/records.h"
#include "arp/front/modbus_rtu_front_driver.h"
#include "arp/protocol/modbus_rtu_session.h"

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

ModbusRtuPortChannel::ModbusRtuPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_modbus(nullptr)
    , m_modbusDriver(nullptr)
    , m_pollTimer()
    , m_controlTimer()
    , m_nextPoint(0)
    , m_pending()
    , m_lastBusMs(0)
    , m_sendTimer()
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
    m_sendTimer.setSingleShot(true);
    connect(&m_sendTimer, SIGNAL(timeout()), this, SLOT(trySendControl()));
    connect(this, SIGNAL(trafficObserved(bool, int, QByteArray)), this,
            SLOT(onTraffic(bool, int, QByteArray)));
}

void ModbusRtuPortChannel::onTraffic(bool, int, const QByteArray&)
{
    m_lastBusMs = QDateTime::currentMSecsSinceEpoch();
}

qint64 ModbusRtuPortChannel::silenceLeftMs() const
{
    const qint64 silence = protocol::modbusRtuSilenceMs(portConfig().port.serial.PARAASYNBAUD);
    const qint64 left = m_lastBusMs + silence - QDateTime::currentMSecsSinceEpoch();
    return left > 0 ? left : 0;
}

// 排队的写命令：没有请求在等应答、线路静默满了才发；否则过一会儿再看。
void ModbusRtuPortChannel::trySendControl()
{
    if (!m_pending.active || m_pending.sent || m_modbusDriver == nullptr) {
        return;
    }
    // 链路已经判超时（正等着事件循环重建会话）时不再把排队的写命令发出去，留给重建回报拒绝。
    if (m_modbus->linkState() == protocol::LinkStateTimeout) {
        return;
    }
    const qint64 left = silenceLeftMs();
    if (m_modbus->hasOutstanding() || left > 0) {
        m_sendTimer.start(static_cast<int>(left > 0 ? left : 1));
        return;
    }
    if (!m_modbusDriver->sendRequest(m_pending.request)) {
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    m_pending.sent = true;
}

ModbusRtuPortChannel::~ModbusRtuPortChannel()
{
    destroySession();
}

bool ModbusRtuPortChannel::buildSession()
{
    // 重建会话时把还没等来应答或仍在排队的写命令报回：没发出的一定没执行（拒绝），已发出的状态不明（超时）。
    if (m_pending.active) {
        finishControl(m_pending.sent ? arp::scada::control_result::Timeout
                                     : arp::scada::control_result::Rejected);
    }
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = kProtocolIdModbusRtu;
    name.protocolName = QString::fromLatin1("Modbus RTU");
    name.realProtocolId = QString::fromLatin1("MODBUS-RTU");
    name.tagInfo = QString::fromLatin1("RTU");

    m_modbus = new protocol::ModbusRtuSession(name);
    m_modbus->setCommPort(portConfig().port);
    m_modbus->setTimeoutConfig(portConfig().timeout);
    if (dualRequested()) {
        m_modbus->setSerialDualNet(portConfig().binding);
    }
    m_modbusDriver = new ModbusRtuFrontDriver(m_modbus, transport(protocol::NetSideA),
                                              transport(protocol::NetSideB), this);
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

void ModbusRtuPortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    m_sendTimer.stop();
    delete m_modbus;
    m_modbus = nullptr;
    m_modbusDriver = nullptr;
}

void ModbusRtuPortChannel::onPollTimer()
{
    const QVector<PointBinding>& points = portConfig().points;
    if (m_modbusDriver == nullptr || points.isEmpty() || m_modbus->hasOutstanding()) {
        return;
    }
    // 排队的写命令先发；线路还没静默满 3.5 个字符时这一轮不发。
    if (m_pending.active && !m_pending.sent) {
        trySendControl();
        return;
    }
    if (silenceLeftMs() > 0) {
        return;
    }
    // 任一侧连上就可以轮询，会话按双网语义选择发送侧。
    if (!m_modbusDriver->sideOpen(protocol::NetSideA) && !m_modbusDriver->sideOpen(protocol::NetSideB)) {
        return;
    }
    const PointBinding& point = points.at(m_nextPoint % points.size());
    ++m_nextPoint;

    const int unitAddr = point.deviceAddress >= 0 ? point.deviceAddress : portConfig().slaveAddress;
    const quint8 slave = static_cast<quint8>(unitAddr);
    protocol::ModbusRequest request;
    protocol::SessionError bound = protocol::SessionRejected;
    if (point.role == protocol::RoleDigital) {
        bound = protocol::ModbusRtuSession::bindRead(
            protocol::ModbusRtuSession::digitalPoint(point.pointId, point.signalId),
            protocol::ModbusReadDiscreteInputs, slave, 1, &request);
    } else if (point.role == protocol::RolePower) {
        bound = protocol::ModbusRtuSession::bindRead(
            protocol::ModbusRtuSession::powerPoint(point.pointId, point.signalId),
            protocol::ModbusReadHoldingRegisters, slave, 1, &request);
    } else {
        bound = protocol::ModbusRtuSession::bindRead(
            protocol::ModbusRtuSession::analogPoint(point.pointId, point.signalId),
            protocol::ModbusReadHoldingRegisters, slave, 1, &request);
    }
    if (bound == protocol::SessionOk) {
        m_modbusDriver->sendRequest(request);
    }
}

bool ModbusRtuPortChannel::handleCommand(const ControlBinding& binding,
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
        // 一次只做一个写命令。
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
        bound = protocol::ModbusRtuSession::bindWriteCoils(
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
        bound = protocol::ModbusRtuSession::bindWriteRegisters(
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
    m_pending.deadlineMs = QDateTime::currentMSecsSinceEpoch() + portConfig().controlTimeoutMs;
    trySendControl();
    return true;
}

void ModbusRtuPortChannel::onControlTimer()
{
    if (m_pending.active && QDateTime::currentMSecsSinceEpoch() >= m_pending.deadlineMs) {
        // 已发出的写命令超时后必须停止底层重发，防止超时后再次触发设备动作。
        if (m_pending.sent && m_modbus != nullptr) {
            m_modbus->cancelOutstanding();
        }
        finishControl(arp::scada::control_result::Timeout);
    }
}

void ModbusRtuPortChannel::finishControl(int result)
{
    m_sendTimer.stop();
    m_pending.active = false;
    m_pending.sent = false;
    reportControl(m_pending.ctrlSignalId, m_pending.controlStep, result);
}

void ModbusRtuPortChannel::onMessage(const protocol::ModbusMessage& message)
{
    // 应答收完：排队的写命令等静默满了再发。
    QTimer::singleShot(0, this, SLOT(trySendControl()));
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
