#include "arp/front/can_port_channel.h"

#include "arp/front/can_front_driver.h"
#include "arp/front/front_log.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/can_session.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>

#include <cmath>
#include <cstring>

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;
// 遥控超时检查间隔（毫秒）。
const int kControlTickMs = 100;

quint32 u32Be(const quint8* data)
{
    return (static_cast<quint32>(data[0]) << 24) | (static_cast<quint32>(data[1]) << 16)
           | (static_cast<quint32>(data[2]) << 8) | static_cast<quint32>(data[3]);
}

quint16 u16Be(const quint8* data)
{
    return static_cast<quint16>((static_cast<quint16>(data[0]) << 8) | static_cast<quint16>(data[1]));
}

bool decodeAnalog(const protocol::CanFrame& frame, double* value)
{
    if (frame.dlc >= 4) {
        const quint32 bits = u32Be(frame.data);
        float f = 0.0f;
        std::memcpy(&f, &bits, sizeof(f));
        if (!std::isfinite(f)) {
            return false;
        }
        *value = static_cast<double>(f);
        return true;
    }
    if (frame.dlc >= 2) {
        *value = static_cast<double>(static_cast<qint16>(u16Be(frame.data)));
        return true;
    }
    if (frame.dlc == 1) {
        *value = static_cast<double>(frame.data[0]);
        return true;
    }
    return false;
}

bool decodePower(const protocol::CanFrame& frame, double* value)
{
    if (frame.dlc >= 4) {
        *value = static_cast<double>(u32Be(frame.data));
        return true;
    }
    if (frame.dlc >= 2) {
        *value = static_cast<double>(u16Be(frame.data));
        return true;
    }
    if (frame.dlc == 1) {
        *value = static_cast<double>(frame.data[0]);
        return true;
    }
    return false;
}

}  // namespace

CanPortChannel::CanPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_can(nullptr)
    , m_canDriver(nullptr)
    , m_pollTimer()
    , m_controlTimer()
    , m_nextPoint(0)
    , m_activePollPoint(-1)
    , m_failedPoints()
    , m_pending()
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
}

CanPortChannel::~CanPortChannel()
{
    destroySession();
}

bool CanPortChannel::buildSession()
{
    if (m_pending.active) {
        finishControl(arp::scada::control_result::Timeout);
    }
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = kProtocolIdCan;
    name.protocolName = QString::fromLatin1("CAN");
    name.realProtocolId = QString::fromLatin1("CAN");
    name.tagInfo = QString::fromLatin1("CAN");

    m_can = new protocol::CanSession(name);
    m_can->setCommPort(portConfig().port);
    m_can->setTimeoutConfig(portConfig().timeout);
    if (dualRequested()) {
        m_can->setSerialDualNet(portConfig().binding);
    }
    if (portConfig().points.size() > 1) {
        m_can->setMultiSlaveBus(true);
    }
    if (!protocol::commPortOpen(portConfig().port)
        || !protocol::canLinkUsable(portConfig().port.can)) {
        logError(QStringLiteral("端口 %1 CAN 参数未就绪（需打开端口且 PARACANSPEED > 0）")
                     .arg(static_cast<qlonglong>(portConfig().port.PORTID)));
        delete m_can;
        m_can = nullptr;
        return false;
    }

    m_canDriver = new CanFrontDriver(m_can, transport(protocol::NetSideA),
                                     transport(protocol::NetSideB), this);
    m_driver = m_canDriver;
    connect(m_canDriver, SIGNAL(frameReceived(arp::protocol::CanFrame)), this,
            SLOT(onFrame(arp::protocol::CanFrame)));

    const int pollMs = portConfig().port.POLLINGINTV;
    m_pollTimer.setInterval(pollMs > 0 ? pollMs : kDefaultPollMs);
    m_pollTimer.start();
    m_controlTimer.start();
    m_activePollPoint = -1;
    m_failedPoints.clear();
    m_pending = PendingControl();
    return true;
}

bool CanPortChannel::handleLinkTimeout()
{
    if (m_pending.active) {
        finishControl(arp::scada::control_result::Timeout);
        if (m_can != nullptr && portConfig().points.size() > 1) {
            m_can->clearSlaveTimeout();
            QTimer::singleShot(0, this, SLOT(onPollTimer()));
            return true;
        }
        return false;
    }
    const QVector<PointBinding>& points = portConfig().points;
    if (points.size() <= 1 || m_can == nullptr || m_canDriver == nullptr) {
        return false;
    }
    if (m_activePollPoint >= 0 && m_activePollPoint < points.size()) {
        markPointInvalid(points.at(m_activePollPoint));
        m_failedPoints.insert(m_activePollPoint);
    }
    if (m_failedPoints.size() < points.size()) {
        m_can->clearSlaveTimeout();
        QTimer::singleShot(0, this, SLOT(onPollTimer()));
        return true;
    }
    m_failedPoints.clear();
    if (m_canDriver->failoverOnBusTimeout()) {
        QTimer::singleShot(0, this, SLOT(onPollTimer()));
        return true;
    }
    return false;
}

void CanPortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    delete m_can;
    m_can = nullptr;
    m_canDriver = nullptr;
}

void CanPortChannel::onPollTimer()
{
    const QVector<PointBinding>& points = portConfig().points;
    if (m_canDriver == nullptr || points.isEmpty() || m_can->hasOutstanding()) {
        return;
    }
    if (!m_canDriver->sideOpen(protocol::NetSideA) && !m_canDriver->sideOpen(protocol::NetSideB)) {
        return;
    }
    const int pointIdx = m_nextPoint % points.size();
    const PointBinding& point = points.at(pointIdx);
    m_activePollPoint = pointIdx;
    ++m_nextPoint;

    protocol::CanFrame request;
    request.identifier = static_cast<quint32>(point.pointId);
    request.extended = portConfig().port.can.extended();
    request.remote = true;
    request.dlc = point.role == protocol::RoleDigital ? 1 : 4;
    request.role = point.role;
    request.channel = point.pointId;
    m_canDriver->sendFrame(request, true);
}

bool CanPortChannel::supportsCommand(const ControlBinding& binding,
                                     const rtdb::CommandValue& command) const
{
    Q_UNUSED(binding);
    if (m_canDriver == nullptr) {
        return false;
    }
    const qint64 type = command.CONTROLTYPE;
    const bool isSwitch = type == arp::scada::control_type::SinglePoint
                          || type == arp::scada::control_type::DoublePoint
                          || type == arp::scada::control_type::ModbusCoil;
    const bool isInt16 = type == arp::scada::control_type::ModbusRegister
                         || type == arp::scada::control_type::SetpointScaled;
    const bool isFloat = type == arp::scada::control_type::SetpointFloat;
    return isSwitch || isInt16 || isFloat;
}

bool CanPortChannel::isControlBusy() const
{
    return m_pending.active || (m_can != nullptr && m_can->hasOutstanding());
}

bool CanPortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    if (m_canDriver == nullptr || isControlBusy()) {
        return false;
    }
    const ControlBinding& binding = item.binding;
    const rtdb::CommandValue& command = item.command;
    const qint64 type = command.CONTROLTYPE;
    const bool isSwitch = type == arp::scada::control_type::SinglePoint
                          || type == arp::scada::control_type::DoublePoint
                          || type == arp::scada::control_type::ModbusCoil;
    const bool isInt16 = type == arp::scada::control_type::ModbusRegister
                         || type == arp::scada::control_type::SetpointScaled;
    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int controlStep = static_cast<int>(command.controlStep);
    if (controlStep != arp::scada::control_phase::Executing
        && controlStep != arp::scada::control_phase::Idle) {
        completeActiveControl(arp::scada::control_result::Success);
        return true;
    }
    const int targetPointId = binding.pointIdForOper(command.OPERTYPE);
    if (targetPointId < 0) {
        return false;
    }

    protocol::CanFrame frame;
    frame.identifier = static_cast<quint32>(targetPointId);
    frame.extended = portConfig().port.can.extended();
    frame.remote = false;
    frame.channel = targetPointId;
    if (isSwitch) {
        frame.role = protocol::RoleCommand;
        frame.dlc = 1;
        frame.data[0] = command.OPERTYPE == arp::scada::oper_type::Close ? 1 : 0;
    } else if (isInt16) {
        const double value = hasControlEngineering(binding)
                                 ? reverseControlEngineering(binding, command.SETTINGVALUE)
                                 : command.SETTINGVALUE;
        if (!std::isfinite(value) || value < -32768.0 || value > 32767.0) {
            return false;
        }
        frame.role = protocol::RoleSetpoint;
        const quint16 raw = static_cast<quint16>(static_cast<qint16>(qRound(value)));
        frame.dlc = 2;
        frame.data[0] = static_cast<quint8>((raw >> 8) & 0xFF);
        frame.data[1] = static_cast<quint8>(raw & 0xFF);
    } else {
        const double rawValue = hasControlEngineering(binding)
                                    ? reverseControlEngineering(binding, command.SETTINGVALUE)
                                    : command.SETTINGVALUE;
        if (!std::isfinite(rawValue) || std::fabs(rawValue) > 3.4028234663852886e38) {
            return false;
        }
        frame.role = protocol::RoleSetpoint;
        const float value = static_cast<float>(rawValue);
        quint32 bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        frame.dlc = 4;
        frame.data[0] = static_cast<quint8>((bits >> 24) & 0xFF);
        frame.data[1] = static_cast<quint8>((bits >> 16) & 0xFF);
        frame.data[2] = static_cast<quint8>((bits >> 8) & 0xFF);
        frame.data[3] = static_cast<quint8>(bits & 0xFF);
    }

    if (!m_canDriver->sendFrame(frame, true)) {
        if (m_can != nullptr) {
            m_can->cancelUnsent();
        }
        return false;
    }
    m_pending.active = true;
    m_pending.ctrlSignalId = ctrlSignalId;
    m_pending.pointId = targetPointId;
    m_pending.controlStep = controlStep;
    m_pending.expectedDlc = frame.dlc;
    std::memcpy(m_pending.expectedData, frame.data, sizeof(m_pending.expectedData));
    m_pending.deadlineMs =
        static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) + portConfig().controlTimeoutMs;
    return true;
}

void CanPortChannel::onControlTimer()
{
    if (m_pending.active
        && static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) >= m_pending.deadlineMs) {
        // 遥控已判超时，撤销底层 CAN 会话重发，避免超时后继续下发动作帧。
        if (m_can != nullptr) {
            m_can->cancelOutstanding();
        }
        finishControl(arp::scada::control_result::Timeout);
        return;
    }
    if (!isControlBusy() && controlScheduler().totalQueuedCount() > 0) {
        scheduleControlPump();
    }
}

void CanPortChannel::finishControl(int result)
{
    m_pending.active = false;
    completeActiveControl(result);
}

void CanPortChannel::onFrame(const protocol::CanFrame& frame)
{
    if (frame.error != protocol::SessionOk) {
        logThrottled(0, QStringLiteral("CAN 端口 %1 收到异常帧（错误 %2）")
                            .arg(static_cast<qlonglong>(portConfig().port.PORTID))
                            .arg(static_cast<int>(frame.error)));
        if (!isControlBusy() && controlScheduler().totalQueuedCount() > 0) {
            scheduleControlPump();
        }
        return;
    }
    if (frame.remote) {
        return;
    }
    const int id = static_cast<int>(frame.identifier);
    const QVector<PointBinding>& points = portConfig().points;
    for (int i = 0; i < points.size(); ++i) {
        if (points.at(i).pointId == id) {
            m_failedPoints.remove(i);
        }
    }
    if (m_pending.active && id == m_pending.pointId && frame.dlc == m_pending.expectedDlc
        && std::memcmp(frame.data, m_pending.expectedData, m_pending.expectedDlc) == 0) {
        finishControl(arp::scada::control_result::Success);
    } else if (!isControlBusy() && controlScheduler().totalQueuedCount() > 0) {
        scheduleControlPump();
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const PointBinding* digital = findPoint(protocol::RoleDigital, id)) {
        if (frame.dlc >= 1) {
            sink()->writeDigital(digital->signalId, frame.data[0] != 0 ? 1.0 : 0.0, 0, now);
        } else {
            markPointInvalid(*digital);
        }
    }
    if (const PointBinding* analog = findPoint(protocol::RoleAnalog, id)) {
        double value = 0.0;
        if (decodeAnalog(frame, &value)) {
            sink()->writeAnalog(analog->signalId, applyPointEngineering(*analog, value), 0, now);
        } else {
            markPointInvalid(*analog);
        }
    }
    if (const PointBinding* power = findPoint(protocol::RolePower, id)) {
        double value = 0.0;
        if (decodePower(frame, &value)) {
            sink()->writePower(power->signalId, applyPointEngineering(*power, value), 0, now);
        } else {
            markPointInvalid(*power);
        }
    }
}

}  // namespace front
}  // namespace arp
