#include "arp/front/iec103_port_channel.h"

#include "arp/front/iec103_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec103_session.h"
#include "arp/scada/records.h"

#include <QtCore/QDateTime>
#include <QtCore/QTimer>

#include <cstdint>
#include <vector>

namespace arp {
namespace front {

namespace {

// POLLINGINTV 为空或不合法时的轮询间隔（毫秒）。
const int kDefaultPollMs = 1000;
// 一般命令超时的检查间隔（毫秒）。
const int kControlTickMs = 100;
// 总召唤的询问标识。
const quint8 kGiScn = 1;
// 103 的传送原因：自发、本地操作、远方操作的带时标遥信是事件，进 SOE 队列；总召唤（9）等只更新断面。
const quint8 kCotSpontaneous = 1;
const quint8 kCotLocalOperation = 11;
const quint8 kCotRemoteOperation = 12;
const quint8 kCotCommandPositive = 20;
const quint8 kCotCommandNegative = 21;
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
    , m_controlTimer()
    , m_units()
    , m_failedUnits()
    , m_activeUnitIndex(0)
    , m_nextUnitCursor(0)
    , m_pending()
    , m_nextRii(1)
{
    m_pollTimer.setInterval(kDefaultPollMs);
    connect(&m_pollTimer, SIGNAL(timeout()), this, SLOT(onPollTimer()));
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
}

Iec103PortChannel::~Iec103PortChannel()
{
    destroySession();
}

int Iec103PortChannel::findUnitIndex(quint8 addr) const
{
    for (int i = 0; i < m_units.size(); ++i) {
        if (m_units.at(i).addr == addr) {
            return i;
        }
    }
    return -1;
}

void Iec103PortChannel::initUnits()
{
    m_units.clear();
    const auto addUnit = [this](int addr) {
        if (addr < 0 || addr > 254) {
            return;
        }
        const quint8 uAddr = static_cast<quint8>(addr);
        if (findUnitIndex(uAddr) >= 0) {
            return;
        }
        UnitState u;
        u.addr = uAddr;
        m_units.append(u);
    };
    addUnit(portConfig().slaveAddress);
    addUnit(portConfig().commonAddress);
    for (int i = 0; i < portConfig().points.size(); ++i) {
        addUnit(portConfig().points.at(i).deviceAddress);
    }
    for (int i = 0; i < portConfig().controls.size(); ++i) {
        addUnit(portConfig().controls.at(i).deviceAddress);
    }
    if (m_units.isEmpty()) {
        UnitState fallback;
        fallback.addr = static_cast<quint8>(portConfig().slaveAddress);
        m_units.append(fallback);
    }
    m_activeUnitIndex = m_nextUnitCursor % m_units.size();
    m_failedUnits.clear();
}

bool Iec103PortChannel::buildSession()
{
    if (m_pending.active) {
        finishControl(m_pending.sent ? arp::scada::control_result::Timeout
                                     : arp::scada::control_result::Rejected);
    }
    protocol::ProtocolName name;
    name.protocolsId = portConfig().binding.protocolsId;
    name.protocolId = kProtocolIdIec103;
    name.protocolName = QString::fromLatin1("IEC 60870-5-103");
    name.realProtocolId = QString::fromLatin1("IEC103");
    name.tagInfo = QString::fromLatin1("103");

    initUnits();
    m_iec103 = new protocol::Iec103Session(name);
    m_iec103->setLinkAddress(m_units.at(m_activeUnitIndex).addr);
    m_iec103->setCommonAddress(m_units.at(m_activeUnitIndex).addr);
    m_iec103->setCommPort(portConfig().port);
    m_iec103->setTimeoutConfig(portConfig().timeout);
    m_iec103->setTimeSpec(portConfig().iec104.cp56Local ? Qt::LocalTime : Qt::UTC);
    if (dualRequested()) {
        m_iec103->setSerialDualNet(portConfig().binding);
    }
    if (m_units.size() > 1) {
        m_iec103->setMultiSlaveBus(true);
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
    m_controlTimer.start();
    m_pending = PendingControl();
    return true;
}

bool Iec103PortChannel::handleLinkTimeout()
{
    if (m_units.size() <= 1 || m_iec103 == nullptr || m_iec103Driver == nullptr) {
        return false;
    }
    if (m_activeUnitIndex < 0 || m_activeUnitIndex >= m_units.size()) {
        return false;
    }
    UnitState& u = m_units[m_activeUnitIndex];
    const int addr = static_cast<int>(u.addr);
    u.resetSent = false;
    u.giSent = false;
    u.class1Pending = false;
    m_failedUnits.insert(addr);
    if (m_failedUnits.size() < m_units.size()) {
        invalidateDevicePoints(addr, QStringLiteral("装置无应答"));
        m_iec103->clearSlaveTimeout();
        QTimer::singleShot(0, this, SLOT(onPollTimer()));
        return true;
    }
    m_failedUnits.clear();
    if (m_iec103Driver->failoverOnBusTimeout()) {
        QTimer::singleShot(0, this, SLOT(onPollTimer()));
        return true;
    }
    return false;
}

void Iec103PortChannel::destroySession()
{
    m_pollTimer.stop();
    m_controlTimer.stop();
    delete m_iec103;
    m_iec103 = nullptr;
    m_iec103Driver = nullptr;
}

bool Iec103PortChannel::supportsCommand(const ControlBinding& binding,
                                        const rtdb::CommandValue& command) const
{
    Q_UNUSED(binding);
    if (m_iec103Driver == nullptr) {
        return false;
    }
    return command.CONTROLTYPE == arp::scada::control_type::SinglePoint
           || command.CONTROLTYPE == arp::scada::control_type::DoublePoint;
}

bool Iec103PortChannel::isControlBusy() const
{
    return m_pending.active;
}

bool Iec103PortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    if (m_iec103Driver == nullptr || m_pending.active) {
        return false;
    }
    const ControlBinding& binding = item.binding;
    const rtdb::CommandValue& command = item.command;
    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int controlStep = static_cast<int>(command.controlStep);
    if (controlStep != arp::scada::control_phase::Executing
        && controlStep != arp::scada::control_phase::Idle) {
        // IEC 103 一般命令（ASDU 20）直接执行，选择与撤销直接回报成功。
        completeActiveControl(arp::scada::control_result::Success);
        return true;
    }
    const quint8 targetAddr = static_cast<quint8>(
        binding.deviceAddress >= 0 ? binding.deviceAddress : portConfig().slaveAddress);
    const int unitIdx = findUnitIndex(targetAddr);
    if (unitIdx < 0 || !m_units.at(unitIdx).resetSent) {
        return false;
    }
    const int pointKey = binding.pointIdForOper(command.OPERTYPE);
    const int fun = (pointKey >> 8) & 0xFF;
    const int inf = pointKey & 0xFF;
    if (pointKey < 0 || fun > 255 || inf > 255) {
        return false;
    }
    m_pending.active = true;
    m_pending.sent = false;
    m_pending.ctrlSignalId = ctrlSignalId;
    m_pending.controlStep = controlStep;
    m_pending.unitAddress = targetAddr;
    m_pending.fun = fun;
    m_pending.inf = inf;
    m_pending.dco = command.OPERTYPE == arp::scada::oper_type::Close ? 2 : 1;
    m_pending.rii = m_nextRii;
    m_nextRii = static_cast<quint8>(m_nextRii == 255 ? 1 : m_nextRii + 1);
    m_pending.deadlineMs =
        static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) + portConfig().controlTimeoutMs;
    QTimer::singleShot(0, this, SLOT(onPollTimer()));
    return true;
}

void Iec103PortChannel::onControlTimer()
{
    if (m_pending.active
        && static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) >= m_pending.deadlineMs) {
        if (m_pending.sent && m_iec103 != nullptr) {
            m_iec103->cancelOutstanding();
        }
        finishControl(arp::scada::control_result::Timeout);
    }
}

void Iec103PortChannel::finishControl(int result)
{
    m_pending.active = false;
    m_pending.sent = false;
    completeActiveControl(result);
}

void Iec103PortChannel::onPollTimer()
{
    if (m_iec103Driver == nullptr || m_iec103->hasOutstanding() || m_units.isEmpty()) {
        return;
    }
    // 任一侧连上就可以轮询，会话按双网语义选择发送侧。
    if (!m_iec103Driver->sideOpen(protocol::NetSideA) && !m_iec103Driver->sideOpen(protocol::NetSideB)) {
        return;
    }
    if (m_activeUnitIndex >= 0 && m_activeUnitIndex < m_units.size()) {
        m_units[m_activeUnitIndex].fcb = m_iec103->fcb();
    }

    int chosen = -1;
    if (m_pending.active && !m_pending.sent) {
        chosen = findUnitIndex(m_pending.unitAddress);
    }
    if (chosen < 0 && m_activeUnitIndex >= 0 && m_activeUnitIndex < m_units.size()
        && m_units.at(m_activeUnitIndex).class1Pending) {
        chosen = m_activeUnitIndex;
    }
    if (chosen < 0) {
        for (int i = 0; i < m_units.size(); ++i) {
            if (m_units.at(i).class1Pending) {
                chosen = i;
                break;
            }
        }
    }
    if (chosen < 0) {
        chosen = m_nextUnitCursor % m_units.size();
        m_nextUnitCursor = (chosen + 1) % m_units.size();
    }

    UnitState& u = m_units[chosen];
    m_activeUnitIndex = chosen;
    m_iec103->setLinkAddress(u.addr);
    m_iec103->setCommonAddress(u.addr);
    m_iec103->setFcb(u.fcb);

    // 每次只发一条请求，等它被应答或超时后再发下一条：复位、排队命令、总召唤、周期对时、分类数据召唤。
    if (!u.resetSent) {
        u.resetSent = m_iec103Driver->sendResetLink();
        u.fcb = m_iec103->fcb();
        return;
    }
    if (m_pending.active && !m_pending.sent && m_pending.unitAddress == u.addr) {
        if (!m_iec103Driver->sendGeneralCommand(m_pending.fun, m_pending.inf, m_pending.dco,
                                                m_pending.rii)) {
            finishControl(arp::scada::control_result::Rejected);
            return;
        }
        m_pending.sent = true;
        u.fcb = m_iec103->fcb();
        return;
    }
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (!u.giSent || (u.nextGiMs > 0 && nowMono >= u.nextGiMs && !u.class1Pending)) {
        u.giSent = m_iec103Driver->sendGeneralInterrogation(kGiScn);
        if (u.giSent) {
            const qint64 periodMs =
                static_cast<qint64>(iec104GiPeriodSec(portConfig().iec104, false)) * 1000;
            u.nextGiMs = periodMs > 0 ? nowMono + periodMs : 0;
        }
        u.fcb = m_iec103->fcb();
        return;
    }
    const int csSec = portConfig().iec104.csPeriodSec;
    if (csSec > 0 && !u.class1Pending && (u.nextCsMs == 0 || nowMono >= u.nextCsMs)) {
        if (m_iec103Driver->sendTimeSync(QDateTime::currentDateTime())) {
            u.nextCsMs = nowMono + static_cast<qint64>(csSec) * 1000;
        }
        u.fcb = m_iec103->fcb();
        return;
    }
    m_iec103Driver->sendClassPoll(u.class1Pending ? 1 : 2);
    u.fcb = m_iec103->fcb();
}

void Iec103PortChannel::onSideChanged(int, bool)
{
    for (int i = 0; i < m_units.size(); ++i) {
        m_units[i].fcb = false;
        m_units[i].resetSent = false;
        m_units[i].giSent = false;
        m_units[i].class1Pending = false;
    }
}

void Iec103PortChannel::onFrame(const protocol::Iec103Frame& frame)
{
    if (frame.error != protocol::SessionOk) {
        return;
    }
    int unitIdx = -1;
    if (frame.kind == protocol::Iec103FrameVariable) {
        unitIdx = findUnitIndex(frame.commonAddress);
    }
    if (unitIdx < 0 && frame.kind != protocol::Iec103FrameSingle) {
        unitIdx = findUnitIndex(frame.linkAddress);
    }
    if (unitIdx < 0 && m_activeUnitIndex >= 0 && m_activeUnitIndex < m_units.size()) {
        unitIdx = m_activeUnitIndex;
    }
    if (!frame.prm && unitIdx >= 0) {
        const int addr = static_cast<int>(m_units.at(unitIdx).addr);
        m_failedUnits.remove(addr);
        markDeviceOnline(addr);
        // 子站的应答：ACD 在固定帧、可变帧的控制域里；单字符 E5 表示没有一级数据。
        const bool acd = frame.kind != protocol::Iec103FrameSingle && frame.fcbOrAcd;
        m_units[unitIdx].class1Pending = acd;
        if (acd) {
            // 一级数据（变位、事件、总召唤数据）不等下一个轮询周期，应答处理完马上召唤。
            QTimer::singleShot(0, this, SLOT(onPollTimer()));
        }
    }
    if (m_pending.active && m_pending.sent && frame.kind == protocol::Iec103FrameVariable
        && (frame.commonAddress == m_pending.unitAddress
            || frame.linkAddress == m_pending.unitAddress)
        && frame.fun == m_pending.fun && frame.inf == m_pending.inf
        && (frame.cot == kCotCommandPositive || frame.cot == kCotCommandNegative)
        && (frame.sinOrRii == 0 || frame.sinOrRii == m_pending.rii)) {
        finishControl(frame.cot == kCotCommandPositive ? arp::scada::control_result::Success
                                                       : arp::scada::control_result::Rejected);
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (frame.typeId == protocol::Iec103TimeTagged || frame.typeId == protocol::Iec103TimeTaggedRelative) {
        writeDigitalFrame(frame, now);
    } else if (frame.typeId == protocol::Iec103Measurand
               || frame.typeId == protocol::Iec103MeasurandI) {
        writeMeasurands(frame, now);
    } else if (frame.typeId == protocol::Iec103MeasurandRelative) {
        writeMeasurandRelative(frame, now);
    }
}

void Iec103PortChannel::writeMeasurandRelative(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    const int devAddr = frame.commonAddress > 0 ? frame.commonAddress : frame.linkAddress;
    const PointBinding* point =
        findPoint(devAddr, protocol::RoleAnalog, iec103PointKey(frame.fun, frame.inf));
    if (point == nullptr) {
        return;
    }
    const std::int64_t status = frame.measurandValid ? 0 : kQualityInvalid;
    const double value = frame.measurandValid
                             ? applyPointEngineering(*point,
                                                     static_cast<double>(frame.shortCircuitLocation))
                             : 0.0;
    sink()->writeAnalog(point->signalId, value, status, eventTimeOf(frame, nowMs));
}

void Iec103PortChannel::writeDigitalFrame(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    const int devAddr = frame.commonAddress > 0 ? frame.commonAddress : frame.linkAddress;
    const PointBinding* point =
        findPoint(devAddr, protocol::RoleDigital, iec103PointKey(frame.fun, frame.inf));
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
    const int devAddr = frame.commonAddress > 0 ? frame.commonAddress : frame.linkAddress;
    std::vector<rtdb::AnalogValue> batch;
    batch.reserve(static_cast<std::size_t>(frame.measurands.size()));
    for (int i = 0; i < frame.measurands.size() && frame.inf + i <= 255; ++i) {
        const PointBinding* point =
            findPoint(devAddr, protocol::RoleAnalog, iec103PointKey(frame.fun, frame.inf + i));
        if (point == nullptr) {
            continue;
        }
        const protocol::Iec103MeasurandValue& measurand = frame.measurands.at(i);
        const std::int64_t status = (measurand.error ? kQualityInvalid : 0)
                                    | (measurand.overflow ? kQualityOverflow : 0);
        const double value = applyPointEngineering(*point, static_cast<double>(measurand.value));
        rtdb::AnalogValue analog = rtdb::AnalogValue::empty();
        analog.YCSIGNALID = point->signalId;
        analog.REALVALUE = value;
        analog.STATUS = status;
        analog.CURRENTTIMETAG = nowMs;
        batch.push_back(analog);
    }
    if (!batch.empty()) {
        sink()->writeAnalogBatch(batch);
    }
}

}  // namespace front
}  // namespace arp
