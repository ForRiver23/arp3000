#include "arp/front/iec104_port_channel.h"

#include "arp/scada/records.h"
#include "arp/front/front_log.h"
#include "arp/front/iec104_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec104_session.h"

#include <QtCore/QDateTime>

#include <cstdint>

namespace arp {
namespace front {

namespace {

// 站总召唤的限定词 20。
const int kStationGiQualifier = 20;
// 信息体的品质位：SIQ 的 BL、SB、NT、IV（0xF0）；QDS 的 OV、BL、SB、NT、IV（0xF1）。
// 品质为 0 表示有效，与 RTDIGITAL、RTANALOG 的 STATUS 列约定一致。
const int kSiqQualityMask = 0xF0;
const int kQdsQualityMask = 0xF1;
// SIQ 的 SPI 位是遥信值。
const int kSpiMask = 0x01;
// 传送原因：6 激活，8 撤销；对端确认为 7 激活确认，9 撤销确认。
const int kCotActivation = 6;
const int kCotDeactivation = 8;
const int kCotActivationConfirm = 7;
const int kCotDeactivationConfirm = 9;
// 控制超时的检查间隔（毫秒）。
const int kControlTickMs = 100;

}  // namespace

Iec104PortChannel::Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_iec104(nullptr)
    , m_iecDriver(nullptr)
    , m_pending()
    , m_selection()
    , m_controlTimer()
{
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
}

Iec104PortChannel::~Iec104PortChannel()
{
    destroySession();
}

bool Iec104PortChannel::buildSession()
{
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = 104;
    name.protocolName = QString::fromLatin1("IEC 60870-5-104");
    name.realProtocolId = QString::fromLatin1("IEC60870-5-104");
    name.tagInfo = QString::fromLatin1("104");

    m_iec104 = new protocol::Iec104Session(name);
    m_iec104->setCommPort(portConfig().port);
    m_iec104->setCommonAddress(static_cast<quint16>(portConfig().commonAddress));
    if (dualRequested()) {
        m_iec104->setDualNet(portConfig().binding);
    }
    m_iecDriver = new Iec104FrontDriver(m_iec104, transport(protocol::NetSideA),
                                        transport(protocol::NetSideB), this);
    m_driver = m_iecDriver;
    connect(m_iecDriver, SIGNAL(apduReceived(arp::protocol::Iec104Apdu)), this,
            SLOT(onApdu(arp::protocol::Iec104Apdu)));
    // 重建会话时选择和待确认的遥控都作废，对端已经不认识它们。
    m_pending = PendingControl();
    m_selection = Selection();
    m_controlTimer.start();
    return true;
}

void Iec104PortChannel::destroySession()
{
    m_controlTimer.stop();
    delete m_iec104;
    m_iec104 = nullptr;
    m_iecDriver = nullptr;
}

void Iec104PortChannel::onLinkUp()
{
    if (m_iecDriver != nullptr
        && !m_iecDriver->generalInterrogation(static_cast<quint8>(kStationGiQualifier))) {
        logError(QStringLiteral("总召唤无法发出"));
    }
}

bool Iec104PortChannel::handleCommand(const ControlBinding& binding,
                                      const rtdb::CommandValue& command)
{
    if (m_iecDriver == nullptr) {
        return false;
    }
    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int controlStep = static_cast<int>(command.controlStep);
    if (m_pending.active) {
        reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
        return true;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const bool selected = m_selection.active && m_selection.pointId == binding.pointId
                          && now <= m_selection.deadlineMs;
    if (controlStep == arp::scada::control_phase::Selected) {
        return sendControl(binding, command, arp::scada::control_phase::Selected, kCotActivation, true);
    }
    if (controlStep == arp::scada::control_phase::Executing) {
        if (!selected) {
            m_selection.active = false;
            reportControl(ctrlSignalId, controlStep, arp::scada::control_result::NotSelected);
            return true;
        }
        return sendControl(binding, command, arp::scada::control_phase::Executing, kCotActivation, false);
    }
    if (controlStep == arp::scada::control_phase::Cancel) {
        if (!selected) {
            reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Success);
            return true;
        }
        return sendControl(binding, command, arp::scada::control_phase::Cancel, kCotDeactivation, false);
    }
    if (controlStep == arp::scada::control_phase::Idle) {
        // 没有阶段的直接执行，不需要先选择。
        return sendControl(binding, command, arp::scada::control_phase::Idle, kCotActivation,
                           false);
    }
    reportControl(ctrlSignalId, controlStep, arp::scada::control_result::Rejected);
    return true;
}

bool Iec104PortChannel::sendControl(const ControlBinding& binding,
                                    const rtdb::CommandValue& command, int controlStep, quint8 cot,
                                    bool select)
{
    const bool doubleCmd = command.CONTROLTYPE == arp::scada::control_type::DoublePoint;
    const quint32 pointId = static_cast<quint32>(binding.pointId);
    bool sent = false;
    if (doubleCmd) {
        // DCS：1 分，2 合。其他取值按分处理。
        // DCS：2 合，1 分；方向由 OPERTYPE 决定。
        const quint8 dcs = command.OPERTYPE == arp::scada::oper_type::Close ? 2 : 1;
        sent = m_iecDriver->doubleCommand(pointId, protocol::makeDco(dcs, select), cot);
    } else {
        const quint8 sco = protocol::makeSco(command.OPERTYPE == arp::scada::oper_type::Close, select);
        sent = m_iecDriver->singleCommand(pointId, sco, cot);
    }
    if (!sent) {
        reportControl(command.CTRLSIGNALID, controlStep, arp::scada::control_result::Rejected);
        return true;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_pending.active = true;
    m_pending.ctrlSignalId = command.CTRLSIGNALID;
    m_pending.controlStep = controlStep;
    m_pending.pointId = binding.pointId;
    m_pending.doubleCommand = doubleCmd;
    m_pending.deadlineMs = now + portConfig().controlTimeoutMs;
    return true;
}

void Iec104PortChannel::onControlTimer()
{
    if (!m_pending.active || QDateTime::currentMSecsSinceEpoch() < m_pending.deadlineMs) {
        return;
    }
    // 执行或撤销超时，SBO 的选择也一并作废。选择本身超时只影响后续执行，这里不处理。
    if (m_pending.controlStep != arp::scada::control_phase::Selected) {
        m_selection.active = false;
    }
    finishControl(arp::scada::control_result::Timeout);
}

void Iec104PortChannel::finishControl(int result)
{
    m_pending.active = false;
    reportControl(m_pending.ctrlSignalId, m_pending.controlStep, result);
}

void Iec104PortChannel::onControlConfirm(const protocol::Iec104Apdu& apdu)
{
    if (!m_pending.active || apdu.pointId != static_cast<quint32>(m_pending.pointId)) {
        return;
    }
    const bool typeMatches = m_pending.doubleCommand ? apdu.typeId == protocol::C_DC_NA_1
                                                     : apdu.typeId == protocol::C_SC_NA_1;
    const bool isConfirm = apdu.cot == kCotActivationConfirm || apdu.cot == kCotDeactivationConfirm;
    if (!typeMatches || !isConfirm) {
        return;
    }
    if (apdu.negativeConfirm) {
        m_selection.active = false;
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_pending.controlStep == arp::scada::control_phase::Selected) {
        m_selection.active = true;
        m_selection.ctrlSignalId = m_pending.ctrlSignalId;
        m_selection.pointId = m_pending.pointId;
        m_selection.deadlineMs = now + portConfig().controlTimeoutMs;
    } else {
        m_selection.active = false;
    }
    finishControl(arp::scada::control_result::Success);
}

void Iec104PortChannel::onApdu(const protocol::Iec104Apdu& apdu)
{
    if (apdu.format != protocol::Iec104FormatI) {
        return;
    }
    if (apdu.typeId == protocol::C_SC_NA_1 || apdu.typeId == protocol::C_DC_NA_1) {
        onControlConfirm(apdu);
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 timeMs = apdu.hasTime ? apdu.absoluteTime.toMSecsSinceEpoch() : now;
    if (apdu.typeId == protocol::M_SP_NA_1 || apdu.typeId == protocol::M_SP_TB_1) {
        writeDigitalApdu(apdu, timeMs);
    } else if (apdu.typeId == protocol::M_ME_NA_1 || apdu.typeId == protocol::M_ME_NB_1
               || apdu.typeId == protocol::M_ME_NC_1) {
        writeAnalogApdu(apdu, timeMs);
    }
}

void Iec104PortChannel::writeDigitalApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs)
{
    const PointBinding* point = findPoint(protocol::RoleDigital, static_cast<int>(apdu.pointId));
    if (point == nullptr) {
        return;
    }
    const double value = apdu.infoByte & kSpiMask;
    const std::int64_t status = apdu.infoByte & kSiqQualityMask;
    sink()->writeDigital(point->signalId, value, status, timeMs);
    // 带时标的遥信变位同时进 SOE 队列。总召唤里的遥信没有时标，只更新断面。
    if (apdu.typeId == protocol::M_SP_TB_1) {
        sink()->writeSoe(point->signalId, value, status, timeMs);
    }
}

void Iec104PortChannel::writeAnalogApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs)
{
    const PointBinding* point = findPoint(protocol::RoleAnalog, static_cast<int>(apdu.pointId));
    if (point == nullptr) {
        return;
    }
    const double value = apdu.typeId == protocol::M_ME_NC_1
                             ? static_cast<double>(apdu.realValue)
                             : static_cast<double>(apdu.integerValue);
    const std::int64_t status = apdu.infoByte & kQdsQualityMask;
    sink()->writeAnalog(point->signalId, value, status, timeMs);
}

}  // namespace front
}  // namespace arp
