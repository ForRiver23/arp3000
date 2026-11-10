#include "arp/front/iec104_port_channel.h"

#include <QtCore/QDateTime>
#include <cstdint>

#include "arp/front/front_log.h"
#include "arp/front/iec104_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec104_session.h"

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

}  // namespace

Iec104PortChannel::Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent), m_iec104(nullptr), m_iecDriver(nullptr)
{}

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
    return true;
}

void Iec104PortChannel::destroySession()
{
    delete m_iec104;
    m_iec104 = nullptr;
    m_iecDriver = nullptr;
}

void Iec104PortChannel::onLinkUp()
{
    if (m_iecDriver != nullptr &&
        !m_iecDriver->generalInterrogation(static_cast<quint8>(kStationGiQualifier))) {
        logError(QStringLiteral("总召唤无法发出"));
    }
}

void Iec104PortChannel::onApdu(const protocol::Iec104Apdu& apdu)
{
    if (apdu.format != protocol::Iec104FormatI) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 timeMs = apdu.hasTime ? apdu.absoluteTime.toMSecsSinceEpoch() : now;
    if (apdu.typeId == protocol::M_SP_NA_1 || apdu.typeId == protocol::M_SP_TB_1) {
        writeDigitalApdu(apdu, timeMs);
    } else if (apdu.typeId == protocol::M_ME_NA_1 || apdu.typeId == protocol::M_ME_NB_1 ||
               apdu.typeId == protocol::M_ME_NC_1) {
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
