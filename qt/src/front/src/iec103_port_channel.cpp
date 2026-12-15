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

// CP32 只有时、分、毫秒：日期按端口配置的 timeSpec（本地时区或 UTC）取当天。
// 拼出的时刻比现在晚一小时以上的，是前一天的事件（跨零点）。时标无效（IV）时用收到的时刻。
qint64 eventTimeOf(const protocol::Iec103Frame& frame, qint64 nowMs, Qt::TimeSpec timeSpec)
{
    if (!frame.hasCp32 || frame.timeInvalid) {
        return nowMs;
    }
    const Qt::TimeSpec spec = (timeSpec == Qt::UTC) ? Qt::UTC : Qt::LocalTime;
    const QDateTime now = QDateTime::fromMSecsSinceEpoch(nowMs, spec);
    const QTime time(frame.hour, frame.minute, frame.millisecond / 1000, frame.millisecond % 1000);
    if (!time.isValid()) {
        return nowMs;
    }
    qint64 eventMs = QDateTime(now.date(), time, spec).toMSecsSinceEpoch();
    if (eventMs > nowMs + kHourMs) {
        eventMs -= kDayMs;
    } else if (eventMs < nowMs - (kDayMs - kHourMs)) {
        eventMs += kDayMs;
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
    for (int i = 0; i < portConfig().points.size(); ++i) {
        addUnit(portConfig().points.at(i).deviceAddress);
    }
    for (int i = 0; i < portConfig().controls.size(); ++i) {
        addUnit(portConfig().controls.at(i).deviceAddress);
    }
    if (portConfig().slaveAddress > 0) {
        addUnit(portConfig().slaveAddress);
    } else if (m_units.isEmpty() && portConfig().commonAddress > 0) {
        addUnit(portConfig().commonAddress);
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
        if (portConfig().port.PORTTYPE == protocol::CommPortTypeNetwork) {
            m_iec103->setDualNet(portConfig().binding);
        } else {
            m_iec103->setSerialDualNet(portConfig().binding);
        }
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
    if (m_pending.active && m_pending.sent) {
        finishControl(arp::scada::control_result::Timeout);
    }
    if (m_units.size() <= 1 || m_iec103 == nullptr || m_iec103Driver == nullptr) {
        return false;
    }
    if (m_activeUnitIndex < 0 || m_activeUnitIndex >= m_units.size()) {
        return false;
    }
    UnitState& u = m_units[m_activeUnitIndex];
    const int addr = static_cast<int>(u.addr);
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const int pollMs = portConfig().port.POLLINGINTV > 0 ? portConfig().port.POLLINGINTV
                                                         : kDefaultPollMs;
    u.fcb = false;
    u.resetSent = false;
    u.giSent = false;
    u.class1Pending = false;
    u.backoffUntilMs = nowMono + qMax(1500, pollMs * 3);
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
    if (m_iec103Driver == nullptr) {
        return false;
    }
    if (binding.targetKind == rtdb::SetpointTargetArpSet) {
        return true;
    }
    return command.CONTROLTYPE == arp::scada::control_type::SinglePoint
           || command.CONTROLTYPE == arp::scada::control_type::DoublePoint
           || command.CONTROLTYPE == arp::scada::control_type::ModbusRegister
           || arp::scada::control_type::isSetpoint(command.CONTROLTYPE);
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
    const quint8 targetAddr = static_cast<quint8>(
        binding.deviceAddress >= 0 ? binding.deviceAddress : portConfig().slaveAddress);
    const int unitIdx = findUnitIndex(targetAddr);
    const int pointKey = binding.pointIdForOper(command.OPERTYPE);
    const int fun = (pointKey >> 8) & 0xFF;
    const int inf = pointKey & 0xFF;
    if (pointKey < 0 || fun > 255 || inf > 255) {
        return false;
    }

    int wireType = static_cast<int>(command.CONTROLTYPE);
    if (binding.targetKind == rtdb::SetpointTargetArpSet
        && arp::scada::control_type::isSetpoint(binding.setpointType)) {
        wireType = binding.setpointType;
    }
    const bool isSetpointCmd = (binding.targetKind == rtdb::SetpointTargetArpSet)
                               || wireType == arp::scada::control_type::ModbusRegister
                               || arp::scada::control_type::isSetpoint(wireType);
    const bool useGeneric = isSetpointCmd || (fun == protocol::kIec103FunGeneric);

    if (!useGeneric) {
        if (controlStep != arp::scada::control_phase::Executing
            && controlStep != arp::scada::control_phase::Idle) {
            // IEC 103 一般命令（ASDU 20）无预置报文，选择与撤销直接回报成功。
            completeActiveControl(arp::scada::control_result::Success);
            return true;
        }
        if (unitIdx < 0 || !m_units.at(unitIdx).resetSent) {
            return false;
        }
        m_pending = PendingControl();
        m_pending.active = true;
        m_pending.sent = false;
        m_pending.isGeneric = false;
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

    if (unitIdx < 0 || !m_units.at(unitIdx).resetSent) {
        return false;
    }
    // ASDU 10 通用分类写：GIN 组号优先取 FUN（非 254 且 > 0 时），FUN=254 时从 unitPointNo 高低字节或默认组 1 取。
    quint8 ginGroup = (fun > 0 && fun != protocol::kIec103FunGeneric) ? static_cast<quint8>(fun) : 1;
    quint8 ginEntry = static_cast<quint8>(inf);
    if (fun == protocol::kIec103FunGeneric && binding.unitPointNo > 255) {
        ginGroup = static_cast<quint8>((binding.unitPointNo >> 8) & 0xFF);
        ginEntry = static_cast<quint8>(binding.unitPointNo & 0xFF);
    }
    int genericInf = protocol::Iec103InfWriteEntry;
    if (controlStep == arp::scada::control_phase::Selected) {
        genericInf = protocol::Iec103InfWriteWithConfirm;
    } else if (controlStep == arp::scada::control_phase::Executing) {
        genericInf = protocol::Iec103InfWriteWithExec;
    } else if (controlStep == arp::scada::control_phase::Cancel) {
        genericInf = protocol::Iec103InfWriteAbort;
    }

    protocol::Iec103GenericItem gItem;
    if (!isSetpointCmd) {
        const quint8 dpiVal = command.OPERTYPE == arp::scada::oper_type::Close ? 2 : 1;
        gItem = protocol::Iec103GenericItem::makeDpi(ginGroup, ginEntry, dpiVal);
    } else {
        const double rawVal = hasControlEngineering(binding)
                                  ? reverseControlEngineering(binding, command.SETTINGVALUE)
                                  : command.SETTINGVALUE;
        if (!std::isfinite(rawVal)) {
            return false;
        }
        if (wireType == arp::scada::control_type::SetpointScaled
            || wireType == arp::scada::control_type::ModbusRegister) {
            const double rounded = std::round(rawVal);
            if (rounded < -32768.0 || rounded > 32767.0) {
                return false;
            }
            gItem = protocol::Iec103GenericItem::makeInt16(ginGroup, ginEntry,
                                                           static_cast<qint16>(rounded));
        } else if (wireType == arp::scada::control_type::SetpointNormalized) {
            double code = hasControlEngineering(binding) ? std::round(rawVal)
                                                         : std::round(rawVal * 32768.0);
            if (code < -32768.0 || code > 32767.0) {
                return false;
            }
            gItem = protocol::Iec103GenericItem::makeInt16(ginGroup, ginEntry,
                                                           static_cast<qint16>(code));
            gItem.dataType = protocol::Iec103GddFixed;
        } else {
            if (std::fabs(rawVal) > 3.4028234663852886e38) {
                return false;
            }
            gItem = protocol::Iec103GenericItem::makeFloat32(ginGroup, ginEntry,
                                                             static_cast<float>(rawVal));
        }
    }

    m_pending = PendingControl();
    m_pending.active = true;
    m_pending.sent = false;
    m_pending.isGeneric = true;
    m_pending.ctrlSignalId = ctrlSignalId;
    m_pending.controlStep = controlStep;
    m_pending.unitAddress = targetAddr;
    m_pending.fun = protocol::kIec103FunGeneric;
    m_pending.inf = genericInf;
    m_pending.rii = m_nextRii;
    m_pending.genericItem = gItem;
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
    const qint64 nowMono = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (chosen < 0) {
        for (int attempt = 0; attempt < m_units.size(); ++attempt) {
            const int candidate = (m_nextUnitCursor + attempt) % m_units.size();
            if (m_units.at(candidate).backoffUntilMs <= nowMono) {
                chosen = candidate;
                m_nextUnitCursor = (candidate + 1) % m_units.size();
                break;
            }
        }
        if (chosen < 0) {
            chosen = m_nextUnitCursor % m_units.size();
            m_nextUnitCursor = (chosen + 1) % m_units.size();
        }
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
        bool sentOk = false;
        if (m_pending.isGeneric) {
            QVector<protocol::Iec103GenericItem> items;
            items.append(m_pending.genericItem);
            sentOk = m_iec103Driver->sendGenericWrite(m_pending.inf, m_pending.rii, items);
        } else {
            sentOk = m_iec103Driver->sendGeneralCommand(m_pending.fun, m_pending.inf, m_pending.dco,
                                                        m_pending.rii);
        }
        if (!sentOk) {
            m_iec103->cancelUnsent();
            finishControl(arp::scada::control_result::Rejected);
            return;
        }
        m_pending.sent = true;
        u.fcb = m_iec103->fcb();
        return;
    }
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

void Iec103PortChannel::onSideChanged(int netSide, bool open)
{
    if (m_iec103 != nullptr && m_iec103Driver != nullptr && m_iec103->dualNet().enabled()) {
        const int other = protocol::DualNetPath::other(netSide);
        if (open) {
            // 对侧仍在线工作时，备侧恢复建连不打断当前存活主侧的 FCB 与总召状态。
            if (m_iec103Driver->sideOpen(other)) {
                return;
            }
        } else if (m_iec103->dualNet().mode() == protocol::DualRunParallel) {
            if (m_iec103Driver->sideOpen(other)) {
                return;
            }
        } else if (netSide != m_iec103->dualNet().active() && m_iec103Driver->sideOpen(other)) {
            // 主备切换模式下备网闪断，存活主侧照常轮询与遥控，不重置全站 FCB。
            return;
        }
    }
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
        m_units[unitIdx].backoffUntilMs = 0;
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
            || frame.linkAddress == m_pending.unitAddress)) {
        if (m_pending.isGeneric && frame.typeId == protocol::Iec103GenericData
            && (frame.cot == protocol::Iec103CotGenericWrite
                || frame.cot == protocol::Iec103CotGenericWriteCon
                || frame.cot == protocol::Iec103CotGenericWriteNeg)
            && (frame.sinOrRii == 0 || frame.sinOrRii == m_pending.rii)) {
            finishControl(frame.cot == protocol::Iec103CotGenericWriteNeg
                              ? arp::scada::control_result::Rejected
                              : arp::scada::control_result::Success);
        } else if (!m_pending.isGeneric && frame.fun == m_pending.fun && frame.inf == m_pending.inf
                   && (frame.cot == kCotCommandPositive || frame.cot == kCotCommandNegative)
                   && (frame.sinOrRii == 0 || frame.sinOrRii == m_pending.rii)) {
            finishControl(frame.cot == kCotCommandPositive ? arp::scada::control_result::Success
                                                           : arp::scada::control_result::Rejected);
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (frame.typeId == protocol::Iec103TimeTagged || frame.typeId == protocol::Iec103TimeTaggedRelative) {
        writeDigitalFrame(frame, now);
    } else if (frame.typeId == protocol::Iec103Measurand
               || frame.typeId == protocol::Iec103MeasurandI) {
        writeMeasurands(frame, now);
    } else if (frame.typeId == protocol::Iec103MeasurandRelative) {
        writeMeasurandRelative(frame, now);
    } else if (frame.typeId == protocol::Iec103GenericData) {
        writeGenericData(frame, now);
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
    if (!frame.measurandValid) {
        markPointInvalid(*point);
        return;
    }
    const double value =
        applyPointEngineering(*point, static_cast<double>(frame.shortCircuitLocation));
    const Qt::TimeSpec spec = m_iec103 != nullptr ? m_iec103->timeSpec() : Qt::LocalTime;
    sink()->writeAnalog(point->signalId, value, 0, eventTimeOf(frame, nowMs, spec));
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
        const Qt::TimeSpec spec = m_iec103 != nullptr ? m_iec103->timeSpec() : Qt::LocalTime;
        sink()->writeSoe(point->signalId, value, status, eventTimeOf(frame, nowMs, spec));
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

void Iec103PortChannel::writeGenericData(const protocol::Iec103Frame& frame, qint64 nowMs)
{
    if (frame.prm || frame.cot == protocol::Iec103CotGenericWriteNeg
        || frame.cot == protocol::Iec103CotGenericReadNeg) {
        return;
    }
    const int devAddr = frame.commonAddress > 0 ? frame.commonAddress : frame.linkAddress;
    std::vector<rtdb::AnalogValue> analogBatch;
    std::vector<rtdb::DigitalValue> digitalBatch;
    std::vector<rtdb::SoeValue> soeBatch;
    std::vector<rtdb::PowerValue> powerBatch;

    for (int i = 0; i < frame.genericItems.size(); ++i) {
        const protocol::Iec103GenericItem& item = frame.genericItems.at(i);
        if (item.kod != protocol::Iec103KodActualValue && item.kod != protocol::Iec103KodNone) {
            continue;
        }
        const int keyByGroup = iec103PointKey(item.group, item.entry);
        const int keyByGenFun = iec103PointKey(protocol::kIec103FunGeneric, item.entry);

        const PointBinding* digPt = findPoint(devAddr, protocol::RoleDigital, keyByGroup);
        if (digPt == nullptr) {
            digPt = findPoint(devAddr, protocol::RoleDigital, keyByGenFun);
        }
        if (digPt != nullptr && (item.hasDigital || item.hasNumeric)) {
            int dpiVal = item.dpi;
            if (!item.hasDigital) {
                dpiVal = (item.numericValue != 0.0) ? 2 : 1;
            }
            const bool valid = (dpiVal == 1 || dpiVal == 2) && !item.numericError;
            const double val = (dpiVal == 2) ? 1.0 : 0.0;
            const std::int64_t status = valid ? 0 : kQualityInvalid;
            qint64 itemTimeMs = nowMs;
            if (item.hasCp32 && !item.timeInvalid) {
                protocol::Iec103Frame tmp = frame;
                tmp.hasCp32 = true;
                tmp.timeInvalid = false;
                tmp.hour = item.hour;
                tmp.minute = item.minute;
                tmp.millisecond = item.millisecond;
                itemTimeMs = eventTimeOf(tmp, nowMs, m_iec103->timeSpec());
            }
            rtdb::DigitalValue dig = rtdb::DigitalValue::empty();
            dig.YXSIGNALID = digPt->signalId;
            dig.REALVALUE = val;
            dig.STATUS = status;
            dig.CURRENTTIMETAG = nowMs;
            digitalBatch.push_back(dig);
            if (item.hasCp32 || isEventCot(frame.cot)) {
                rtdb::SoeValue soe = rtdb::SoeValue::empty();
                soe.YXSIGNALID = digPt->signalId;
                soe.REALVALUE = val;
                soe.STATUS = status;
                soe.CURRENTTIMETAG = itemTimeMs;
                soeBatch.push_back(soe);
            }
            continue;
        }

        const PointBinding* ycPt = findPoint(devAddr, protocol::RoleAnalog, keyByGroup);
        if (ycPt == nullptr) {
            ycPt = findPoint(devAddr, protocol::RoleAnalog, keyByGenFun);
        }
        if (ycPt != nullptr) {
            if (item.numericError || !item.hasNumeric) {
                markPointInvalid(*ycPt);
                continue;
            }
            const std::int64_t status = item.numericOverflow ? kQualityOverflow : 0;
            rtdb::AnalogValue analog = rtdb::AnalogValue::empty();
            analog.YCSIGNALID = ycPt->signalId;
            analog.REALVALUE = applyPointEngineering(*ycPt, item.numericValue);
            analog.STATUS = status;
            analog.CURRENTTIMETAG = nowMs;
            analogBatch.push_back(analog);
            continue;
        }

        const PointBinding* ymPt = findPoint(devAddr, protocol::RolePower, keyByGroup);
        if (ymPt == nullptr) {
            ymPt = findPoint(devAddr, protocol::RolePower, keyByGenFun);
        }
        if (ymPt != nullptr) {
            if (item.numericError || !item.hasNumeric) {
                markPointInvalid(*ymPt);
                continue;
            }
            rtdb::PowerValue power = rtdb::PowerValue::empty();
            power.YMSIGNALID = ymPt->signalId;
            power.REALVALUE = applyPointEngineering(*ymPt, item.numericValue);
            power.STATUS = 0;
            power.CURRENTTIMETAG = nowMs;
            powerBatch.push_back(power);
        }
    }

    if (!digitalBatch.empty()) {
        sink()->writeDigitalBatch(digitalBatch);
    }
    if (!soeBatch.empty()) {
        sink()->writeSoeBatch(soeBatch);
    }
    if (!analogBatch.empty()) {
        sink()->writeAnalogBatch(analogBatch);
    }
    if (!powerBatch.empty()) {
        sink()->writePowerBatch(powerBatch);
    }
}

}  // namespace front
}  // namespace arp
