#include "arp/front/iec103_port_channel.h"

#include "arp/front/iec103_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec103_session.h"

#include <QtCore/QDateTime>

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;
// 总召唤的询问标识。
const quint8 kGiScn = 1;

}  // namespace

Iec103PortChannel::Iec103PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_iec103(nullptr)
    , m_iec103Driver(nullptr)
    , m_pollTimer()
    , m_resetSent(false)
    , m_giSent(false)
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
}

Iec103PortChannel::~Iec103PortChannel()
{
    destroySession();
}

bool Iec103PortChannel::buildSession()
{
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = kProtocolIdIec103;
    name.protocolName = QString::fromLatin1("IEC 60870-5-103");
    name.realProtocolId = QString::fromLatin1("IEC103");
    name.tagInfo = QString::fromLatin1("103");

    m_iec103 = new protocol::Iec103Session(name);
    m_iec103->setLinkAddress(static_cast<quint8>(portConfig().slaveAddress));
    m_iec103->setCommonAddress(static_cast<quint8>(portConfig().commonAddress));
    m_iec103->setCommPort(portConfig().port);
    m_iec103->setTimeoutConfig(portConfig().timeout);
    if (dualRequested()) {
        m_iec103->setSerialDualNet(portConfig().binding);
    }
    m_iec103Driver = new Iec103FrontDriver(m_iec103, transport(protocol::NetSideA),
                                           transport(protocol::NetSideB), this);
    m_driver = m_iec103Driver;
    connect(m_iec103Driver, SIGNAL(frameReceived(arp::protocol::Iec103Frame)), this,
            SLOT(onFrame(arp::protocol::Iec103Frame)));
    connect(m_iec103Driver, SIGNAL(sideChanged(int, bool)), this, SLOT(onSideChanged(int, bool)));

    const int pollMs = portConfig().port.POLLINGINTV;
    m_pollTimer.setInterval(pollMs > 0 ? pollMs : kDefaultPollMs);
    m_pollTimer.start();
    m_resetSent = false;
    m_giSent = false;
    return true;
}

void Iec103PortChannel::destroySession()
{
    m_pollTimer.stop();
    delete m_iec103;
    m_iec103 = nullptr;
    m_iec103Driver = nullptr;
}

void Iec103PortChannel::onPollTimer()
{
    if (m_iec103Driver == nullptr || m_iec103->hasOutstanding()) {
        return;
    }
    // 任一侧连上就可以轮询，会话按双网语义选择发送侧。
    if (!m_iec103Driver->sideOpen(protocol::NetSideA) && !m_iec103Driver->sideOpen(protocol::NetSideB)) {
        return;
    }
    // 每次只发一条请求，等它被应答或超时后再发下一条：复位、总召唤、然后一级数据召唤。
    if (!m_resetSent) {
        m_resetSent = m_iec103Driver->sendResetLink();
        return;
    }
    if (!m_giSent) {
        m_giSent = m_iec103Driver->sendGeneralInterrogation(kGiScn);
        return;
    }
    m_iec103Driver->sendClassPoll(1);
}

void Iec103PortChannel::onSideChanged(int, bool)
{
    m_resetSent = false;
    m_giSent = false;
}

void Iec103PortChannel::onFrame(const protocol::Iec103Frame& frame)
{
    if (frame.error != protocol::SessionOk) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const int pointId = iec103PointKey(frame.fun, frame.inf);
    if (frame.typeId == protocol::Iec103TimeTagged || frame.typeId == protocol::Iec103TimeTaggedRelative) {
        const PointBinding* point = findPoint(protocol::RoleDigital, pointId);
        if (point == nullptr) {
            return;
        }
        // DPI：1 为分，2 为合，0 和 3 不确定或无效。
        const bool valid = frame.dpi == 1 || frame.dpi == 2;
        sink()->writeDigital(point->signalId, frame.dpi == 2 ? 1.0 : 0.0, valid ? 0 : 1, now);
    } else if (frame.typeId == protocol::Iec103Measurand) {
        const PointBinding* point = findPoint(protocol::RoleAnalog, pointId);
        if (point == nullptr) {
            return;
        }
        const bool valid = frame.measurandValid && !frame.measurandError && !frame.measurandOverflow;
        sink()->writeAnalog(point->signalId, static_cast<double>(frame.measurand), valid ? 0 : 1, now);
    }
}

}  // namespace front
}  // namespace arp
