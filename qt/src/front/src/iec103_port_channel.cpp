#include "arp/front/iec103_port_channel.h"

#include "arp/front/iec103_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec103_session.h"

#include <QtCore/QDateTime>
#include <QtCore/QTimer>

#include <cstdint>

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;
// 总召唤的询问标识。
const quint8 kGiScn = 1;
// 103 的传送原因：自发、本地操作、远方操作的带时标遥信是事件，进 SOE 队列；总召唤（9）等只更新断面。
const quint8 kCotSpontaneous = 1;
const quint8 kCotLocalOperation = 11;
const quint8 kCotRemoteOperation = 12;
// 实时库 STATUS 的品质位（与 IEC 104 品质描述一致，见 scada 的 quality.h）。
const std::int64_t kQualityOverflow = 0x01;
const std::int64_t kQualityInvalid = 0x80;
const qint64 kHourMs = 3600 * 1000;
const qint64 kDayMs = 24 * kHourMs;

bool isEventCot(quint8 cot)
{
    return cot == kCotSpontaneous || cot == kCotLocalOperation || cot == kCotRemoteOperation;
}

// CP32 只有时、分、毫秒：日期取本机当天（本地时间）。拼出的时刻比现在晚一小时以上的，是前一天的事件
// （跨零点）。时标无效（IV）时用收到的时刻。
qint64 eventTimeOf(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    if (!frame.hasCp32 || frame.timeInvalid) {
        return nowMs;
    }
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(nowMs);
    const QTime time(frame.hour, frame.minute, frame.millisecond / 1000, frame.millisecond % 1000);
    if (!time.isValid()) {
        return nowMs;
    }
    qint64 eventMs = QDateTime(now.date(), time).toMSecsSinceEpoch();
    if (eventMs > nowMs + kHourMs) {
        eventMs -= kDayMs;
    }
    return eventMs;
}

}  // namespace

Iec103PortChannel::Iec103PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent)
    , m_iec103(nullptr)
    , m_iec103Driver(nullptr)
    , m_pollTimer()
    , m_resetSent(false)
    , m_giSent(false)
    , m_class1Pending(false)
    , m_nextGiMs(0)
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
    m_class1Pending = false;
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
    // 每次只发一条请求，等它被应答或超时后再发下一条：复位、总召唤，然后召唤二级数据；
    // 子站报有一级数据（ACD）时召唤一级数据。
    if (!m_resetSent) {
        m_resetSent = m_iec103Driver->sendResetLink();
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!m_giSent || (m_nextGiMs > 0 && now >= m_nextGiMs && !m_class1Pending)) {
        m_giSent = m_iec103Driver->sendGeneralInterrogation(kGiScn);
        if (m_giSent) {
            const qint64 periodMs =
                static_cast<qint64>(iec104GiPeriodSec(portConfig().iec104, false)) * 1000;
            m_nextGiMs = periodMs > 0 ? now + periodMs : 0;
        }
        return;
    }
    m_iec103Driver->sendClassPoll(m_class1Pending ? 1 : 2);
}

void Iec103PortChannel::onSideChanged(int, bool)
{
    m_resetSent = false;
    m_giSent = false;
    m_class1Pending = false;
}

void Iec103PortChannel::onFrame(const protocol::Iec103Frame& frame)
{
    if (frame.error != protocol::SessionOk) {
        return;
    }
    if (!frame.prm) {
        // 子站的应答：ACD 在固定帧、可变帧的控制域里；单字符 E5 表示没有一级数据。
        m_class1Pending = frame.kind != protocol::Iec103FrameSingle && frame.fcbOrAcd;
        if (m_class1Pending) {
            // 一级数据（变位、事件、总召唤数据）不等下一个轮询周期，应答处理完马上召唤。
            QTimer::singleShot(0, this, SLOT(onPollTimer()));
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (frame.typeId == protocol::Iec103TimeTagged || frame.typeId == protocol::Iec103TimeTaggedRelative) {
        writeDigitalFrame(frame, now);
    } else if (frame.typeId == protocol::Iec103Measurand
               || frame.typeId == protocol::Iec103MeasurandI) {
        writeMeasurands(frame, now);
    }
}

void Iec103PortChannel::writeDigitalFrame(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    const PointBinding* point = findPoint(protocol::RoleDigital, iec103PointKey(frame.fun, frame.inf));
    if (point == nullptr) {
        return;
    }
    // DPI：1 为分，2 为合，0 和 3 是中间态或不确定：值按分写，品质置 IV。
    const bool valid = frame.dpi == 1 || frame.dpi == 2;
    const double value = frame.dpi == 2 ? 1.0 : 0.0;
    const std::int64_t status = valid ? 0 : kQualityInvalid;
    sink()->writeDigital(point->signalId, value, status, nowMs);
    if (isEventCot(frame.cot)) {
        sink()->writeSoe(point->signalId, value, status, eventTimeOf(frame, nowMs));
    }
}

void Iec103PortChannel::writeMeasurands(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    for (int i = 0; i < frame.measurands.size() && frame.inf + i <= 255; ++i) {
        const PointBinding* point =
            findPoint(protocol::RoleAnalog, iec103PointKey(frame.fun, frame.inf + i));
        if (point == nullptr) {
            continue;
        }
        const protocol::Iec103MeasurandValue& measurand = frame.measurands.at(i);
        const std::int64_t status = (measurand.error ? kQualityInvalid : 0)
                                    | (measurand.overflow ? kQualityOverflow : 0);
        sink()->writeAnalog(point->signalId, static_cast<double>(measurand.value), status, nowMs);
    }
}

}  // namespace front
}  // namespace arp
