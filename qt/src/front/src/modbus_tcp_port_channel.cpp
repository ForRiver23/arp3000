#include "arp/front/modbus_tcp_port_channel.h"

#include <QtCore/QDateTime>

#include "arp/front/front_log.h"
#include "arp/front/modbus_tcp_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/modbus_rtu_session.h"
#include "arp/protocol/modbus_tcp_session.h"

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;

}  // namespace

ModbusTcpPortChannel::ModbusTcpPortChannel(const PortConfig& config, RtdbSink* sink,
                                           QObject* parent)
    : PortChannel(config, sink, parent),
      m_modbus(nullptr),
      m_modbusDriver(nullptr),
      m_pollTimer(),
      m_nextPoint(0)
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
}

ModbusTcpPortChannel::~ModbusTcpPortChannel()
{
    destroySession();
}

bool ModbusTcpPortChannel::buildSession()
{
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = 502;
    name.protocolName = QString::fromLatin1("Modbus TCP");
    name.realProtocolId = QString::fromLatin1("MODBUS-TCP");
    name.tagInfo = QString::fromLatin1("TCP");

    m_modbus = new protocol::ModbusTcpSession(name);
    m_modbus->setCommPort(portConfig().port);
    // Modbus TCP 只用 A 侧，双网不在本通道范围内。
    m_modbusDriver =
        new ModbusTcpFrontDriver(m_modbus, transport(protocol::NetSideA), nullptr, this);
    m_driver = m_modbusDriver;
    connect(m_modbusDriver, SIGNAL(messageReceived(arp::protocol::ModbusMessage)), this,
            SLOT(onMessage(arp::protocol::ModbusMessage)));

    const int pollMs = portConfig().port.pollingIntv;
    m_pollTimer.setInterval(pollMs > 0 ? pollMs : kDefaultPollMs);
    m_pollTimer.start();
    return true;
}

void ModbusTcpPortChannel::destroySession()
{
    m_pollTimer.stop();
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

    const quint8 slave = static_cast<quint8>(portConfig().slaveAddress);
    protocol::ModbusRequest request;
    protocol::SessionError bound = protocol::SessionRejected;
    if (point.role == protocol::RoleDigital) {
        bound = protocol::ModbusRtuSession::bindRead(
            protocol::ModbusRtuSession::digitalPoint(point.pointId, point.signalId),
            protocol::ModbusReadDiscreteInputs, slave, 1, &request);
    } else {
        bound = protocol::ModbusRtuSession::bindRead(
            protocol::ModbusRtuSession::analogPoint(point.pointId, point.signalId),
            protocol::ModbusReadHoldingRegisters, slave, 1, &request);
    }
    if (bound == protocol::SessionOk) {
        m_modbusDriver->sendRequest(request);
    }
}

void ModbusTcpPortChannel::onMessage(const protocol::ModbusMessage& message)
{
    if (message.error != protocol::SessionOk || message.exception) {
        logError(QStringLiteral("读取信号 %1 失败").arg(static_cast<qlonglong>(message.signalId)));
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (message.role == protocol::RoleDigital && !message.coils.isEmpty()) {
        sink()->writeDigital(message.signalId, message.coils.at(0) ? 1.0 : 0.0, 0, now);
    } else if (message.role == protocol::RoleAnalog && !message.registers.isEmpty()) {
        sink()->writeAnalog(message.signalId, static_cast<double>(message.registers.at(0)), 0, now);
    }
}

}  // namespace front
}  // namespace arp
