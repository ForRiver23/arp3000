#include "arp/front/iec104_port_channel.h"

#include "arp/scada/records.h"
#include "arp/front/front_log.h"
#include "arp/front/iec104_front_driver.h"
#include "arp/front/rtdb_sink.h"
#include "arp/protocol/iec104_session.h"

#include <QtCore/QDateTime>

#include <cmath>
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
// BCR 的品质位：仅映射 IV(0x80) 至 RTPOWER.STATUS；BCR 的 CA(0x40)/CY(0x20) 是脉冲表调整/进位标志，
// 不能混入 STATUS（否则与 quality::NonTopical(0x40) / quality::Substituted(0x20) 人工置数位撞车）。
const int kBcrQualityMask = 0x80;
// SIQ 的 SPI 位是遥信值。
const int kSpiMask = 0x01;
// DIQ 的 DPI：1 分，2 合，0 中间状态，3 不定状态。
const int kDpiMask = 0x03;
const int kDpiOff = 1;
const int kDpiOn = 2;
// 双点处于中间或不定状态时，在 STATUS 上置 IV 位，值按分写，等到确定的分合位置再更新。
const int kQualityInvalid = 0x80;
// 传送原因：6 激活，8 撤销；对端确认为 7 激活确认，9 撤销确认。
const int kCotActivation = 6;
const int kCotDeactivation = 8;
const int kCotActivationConfirm = 7;
const int kCotDeactivationConfirm = 9;
// 对端不认识类型、传送原因、公共地址、信息体地址（44..47），都按否定处理。
const int kCotUnknownFirst = 44;
const int kCotUnknownLast = 47;
// 控制超时的检查间隔（毫秒）。
const int kControlTickMs = 100;
// 周期召唤与对时的检查间隔（毫秒），发送失败后的短退避（毫秒）。
const int kPeriodTickMs = 200;
const qint64 kPeriodicRetryMs = 5000;

}  // namespace

Iec104PortChannel::Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent)
    : PortChannel(config, sink, parent),
      m_iec104(nullptr),
      m_iecDriver(nullptr),
      m_pending(),
      m_selection(),
      m_controlTimer(),
      m_periodTimer(),
      m_nextGiMs(0),
      m_nextCiMs(0),
      m_nextCsMs(0),
      m_commonAddresses(),
      m_targetCommonAddresses()
{
    const auto addAddress = [this](int addr) {
        if (addr < 0 || addr > 0xFFFF) {
            return;
        }
        const quint16 ca = static_cast<quint16>(addr);
        if (ca == protocol::kIec104BroadcastAddress || m_commonAddresses.contains(ca)) {
            return;
        }
        m_commonAddresses.insert(ca);
        m_targetCommonAddresses.append(ca);
    };
    addAddress(portConfig().commonAddress);
    for (int i = 0; i < portConfig().points.size(); ++i) {
        addAddress(portConfig().points.at(i).deviceAddress);
    }
    for (int i = 0; i < portConfig().controls.size(); ++i) {
        addAddress(portConfig().controls.at(i).deviceAddress);
    }
    if (m_targetCommonAddresses.isEmpty()) {
        const quint16 fallback = static_cast<quint16>(portConfig().commonAddress);
        m_commonAddresses.insert(fallback);
        m_targetCommonAddresses.append(fallback);
    }
    m_controlTimer.setInterval(kControlTickMs);
    connect(&m_controlTimer, SIGNAL(timeout()), this, SLOT(onControlTimer()));
    m_periodTimer.setInterval(kPeriodTickMs);
    connect(&m_periodTimer, SIGNAL(timeout()), this, SLOT(onPeriodTimer()));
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
    // t1/t2/t3 取端口配置（缺省 15/10/20 秒，与规约推荐值一致）。
    m_iec104->setTimeoutConfig(portConfig().timeout);
    const Iec104Options& options = portConfig().iec104;
    m_iec104->setTimeSpec(options.cp56Local ? Qt::LocalTime : Qt::UTC);
    if (forwardReceiver()) {
        // 正向隔离的接收方：只收，不发 STARTDT、S 帧、召唤、对时，超时只报通信中断。
        m_iec104->setDirection(protocol::Iec104ReceiveOnly);
        m_iec104->setOneWayTimeoutMs(options.oneWayTimeoutSec * 1000);
    }
    if (dualRequested()) {
        // 双网并行（两侧同发同收）要求两条连接共用一套 I 帧序号，与 104 一条连接一套序号的规则冲突，
        // 不支持：配成并行的也按主备切换运行，备用侧只做 TESTFR 监视。
        protocol::DualNetBinding binding = portConfig().binding;
        if (binding.doubleMainOrMainSlave != 0) {
            logInfo(PortChannel::name() + QStringLiteral(" 双网并行方式不适用于本规约，按主备切换运行"));
            binding.doubleMainOrMainSlave = 0;
        }
        m_iec104->setDualNet(binding);
    }
    m_iecDriver = new Iec104FrontDriver(m_iec104, transport(protocol::NetSideA),
                                        transport(protocol::NetSideB), this);
    m_driver = m_iecDriver;
    connect(m_iecDriver, SIGNAL(apduReceived(arp::protocol::Iec104Apdu)), this,
            SLOT(onApdu(arp::protocol::Iec104Apdu)));
    // 重建会话时选择和待确认的遥控都作废，对端已经不认识它们。等确认的遥控按超时报结果，
    // 不能悄悄丢掉：调用方还在等，而对端是否已经执行不得而知。
    if (m_pending.active) {
        finishControl(arp::scada::control_result::Timeout);
    }
    m_pending = PendingControl();
    m_selection = Selection();
    m_controlTimer.start();
    m_nextGiMs = 0;
    m_nextCiMs = 0;
    m_nextCsMs = 0;
    m_periodTimer.start();
    return true;
}

void Iec104PortChannel::destroySession()
{
    m_controlTimer.stop();
    m_periodTimer.stop();
    delete m_iec104;
    m_iec104 = nullptr;
    m_iecDriver = nullptr;
}

void Iec104PortChannel::onLinkUp()
{
    if (m_iecDriver == nullptr || forwardReceiver()) {
        return;
    }
    sendPeriodic(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()), true);
}

void Iec104PortChannel::onLinkStateChanged(int state)
{
    if (state == protocol::LinkStateUp) {
        return;
    }
    // 链路离开 Up（含双网主备切网进入 LinkStateOpening 重发 STARTDT）：
    // 原连接上的 SBO 选择态与在途遥控全部失效，立即清理并回报超时，防止向未选择的备网误发执行或死等 15s。
    m_selection = Selection();
    if (m_pending.active) {
        finishControl(arp::scada::control_result::Timeout);
    }
}

void Iec104PortChannel::onPeriodTimer()
{
    if (m_iecDriver == nullptr || forwardReceiver() || linkState() != protocol::LinkStateUp) {
        return;
    }
    sendPeriodic(static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()), false);
}

const QVector<quint16>& Iec104PortChannel::targetCommonAddresses() const
{
    return m_targetCommonAddresses;
}

// 链路建立（或子站初始化结束）时先总召；电能召唤、对时周期不为 0 时也先发一次。之后各按周期发。
// 发送失败（如 k 窗口临时满）时按短退避重试，不再直接跳过整个周期。
// 单端口下挂多台装置（多个 COMMADDR）时，逐一按各自公共地址下发，避免遗漏后挂装置。
void Iec104PortChannel::sendPeriodic(qint64 nowMs, bool firstAfterLinkUp)
{
    const Iec104Options& options = portConfig().iec104;
    const qint64 giMs = static_cast<qint64>(iec104GiPeriodSec(options, false)) * 1000;
    const qint64 ciMs = static_cast<qint64>(iec104CiPeriodSec(options)) * 1000;
    const qint64 csMs = static_cast<qint64>(iec104CsPeriodSec(options)) * 1000;
    const QVector<quint16>& addrs = targetCommonAddresses();
    if (firstAfterLinkUp || (m_nextGiMs > 0 && nowMs >= m_nextGiMs)) {
        bool allOk = true;
        for (int i = 0; i < addrs.size(); ++i) {
            if (!m_iecDriver->generalInterrogation(static_cast<quint8>(kStationGiQualifier),
                                                   static_cast<int>(addrs.at(i)))) {
                allOk = false;
            }
        }
        if (allOk) {
            m_nextGiMs = giMs > 0 ? nowMs + giMs : 0;
        } else {
            logError(name() + QStringLiteral(" 总召唤无法发出，稍后重试"));
            m_nextGiMs = nowMs + kPeriodicRetryMs;
        }
    }
    if (ciMs > 0 && (firstAfterLinkUp || (m_nextCiMs > 0 && nowMs >= m_nextCiMs))) {
        bool allOk = true;
        for (int i = 0; i < addrs.size(); ++i) {
            if (!m_iecDriver->counterInterrogation(static_cast<quint8>(options.qcc),
                                                   static_cast<int>(addrs.at(i)))) {
                allOk = false;
            }
        }
        if (allOk) {
            m_nextCiMs = nowMs + ciMs;
        } else {
            logError(name() + QStringLiteral(" 电能召唤无法发出，稍后重试"));
            m_nextCiMs = nowMs + kPeriodicRetryMs;
        }
    }
    if (csMs > 0 && (firstAfterLinkUp || (m_nextCsMs > 0 && nowMs >= m_nextCsMs))) {
        const QDateTime wallNow = QDateTime::currentDateTime();
        bool allOk = true;
        for (int i = 0; i < addrs.size(); ++i) {
            if (!m_iecDriver->clockSync(wallNow, static_cast<int>(addrs.at(i)))) {
                allOk = false;
            }
        }
        if (allOk) {
            m_nextCsMs = nowMs + csMs;
        } else {
            logError(name() + QStringLiteral(" 对时无法发出，稍后重试"));
            m_nextCsMs = nowMs + kPeriodicRetryMs;
        }
    }
}

bool Iec104PortChannel::supportsCommand(const ControlBinding& binding,
                                        const rtdb::CommandValue& command) const
{
    Q_UNUSED(binding);
    Q_UNUSED(command);
    return m_iecDriver != nullptr && !forwardReceiver();
}

bool Iec104PortChannel::isControlBusy() const
{
    return m_pending.active;
}

bool Iec104PortChannel::startScheduledCommand(const ScheduledCommand& item)
{
    if (m_iecDriver == nullptr || m_pending.active) {
        return false;
    }
    const ControlBinding& binding = item.binding;
    const rtdb::CommandValue& command = item.command;
    const qint64 ctrlSignalId = command.CTRLSIGNALID;
    const int targetKind = static_cast<int>(command.targetKind);
    const int controlStep = static_cast<int>(command.controlStep);
    const qint64 now = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    const int targetPointId = binding.pointIdForOper(command.OPERTYPE);
    const quint16 targetCa = static_cast<quint16>(
        binding.deviceAddress >= 0 ? binding.deviceAddress : portConfig().commonAddress);
    const bool selected = m_selection.active && m_selection.ctrlSignalId == ctrlSignalId
                          && m_selection.targetKind == targetKind
                          && m_selection.commonAddress == targetCa
                          && m_selection.pointId == targetPointId && now <= m_selection.deadlineMs;
    if (controlStep == arp::scada::control_phase::Selected) {
        return sendControl(targetCa, targetPointId, binding, command,
                           arp::scada::control_phase::Selected, kCotActivation, true);
    }
    if (controlStep == arp::scada::control_phase::Executing) {
        if (!selected) {
            m_selection.active = false;
            completeActiveControl(arp::scada::control_result::NotSelected);
            return true;
        }
        return sendControl(targetCa, targetPointId, binding, command,
                           arp::scada::control_phase::Executing, kCotActivation, false);
    }
    if (controlStep == arp::scada::control_phase::Cancel) {
        const bool cancelMatch = m_selection.active && m_selection.ctrlSignalId == ctrlSignalId
                                 && m_selection.targetKind == targetKind
                                 && now <= m_selection.deadlineMs;
        if (!cancelMatch) {
            completeActiveControl(arp::scada::control_result::Success);
            return true;
        }
        return sendControl(m_selection.commonAddress, m_selection.pointId, binding, command,
                           arp::scada::control_phase::Cancel, kCotDeactivation, false);
    }
    if (controlStep == arp::scada::control_phase::Idle) {
        // 没有阶段的直接执行，不需要先选择。
        return sendControl(targetCa, targetPointId, binding, command,
                           arp::scada::control_phase::Idle, kCotActivation, false);
    }
    completeActiveControl(arp::scada::control_result::Rejected);
    return true;
}

// 按 RTCONTROL.CONTROLTYPE 或 ARPSET.setpointType 选 ASDU：单点、双点遥控，设点三种，步调节。
// 设点若在关联遥测上配置了 SCALE/SCOPE/TIMESPARA/ADDPARA/PTORCT，则做反工程量换算回规约码值。
bool Iec104PortChannel::buildCommand(const ControlBinding& binding,
                                     const rtdb::CommandValue& command, bool select, int* typeId,
                                     protocol::Iec104Object* object, quint8* infoMask) const
{
    namespace ct = arp::scada::control_type;
    const bool close = command.OPERTYPE == arp::scada::oper_type::Close;
    const quint8 selectBit = select ? 0x80 : 0x00;
    int wireType = static_cast<int>(command.CONTROLTYPE);
    if (binding.targetKind == rtdb::SetpointTargetArpSet && ct::isSetpoint(binding.setpointType)) {
        wireType = binding.setpointType;
    } else if (binding.targetKind == rtdb::SetpointTargetControl
               && ct::isSetpoint(binding.controlType)
               && ct::isSetpoint(command.CONTROLTYPE)) {
        wireType = binding.controlType;
    }
    const bool hasEng = ct::isSetpoint(wireType) && hasControlEngineering(binding);
    const bool floatConvertedToScaled =
        (wireType == ct::SetpointScaled
         && static_cast<int>(command.CONTROLTYPE) == ct::SetpointFloat);
    const double rawSetting =
        hasEng ? reverseControlEngineering(binding, command.SETTINGVALUE) : command.SETTINGVALUE;
    if (!hasEng && !floatConvertedToScaled && ct::isSetpoint(wireType)
        && !ct::settingInRange(wireType, rawSetting)) {
        return false;
    }
    if ((hasEng || floatConvertedToScaled) && !std::isfinite(rawSetting)) {
        return false;
    }
    switch (wireType) {
        case ct::DoublePoint:
            // DCS：2 合，1 分；方向由 OPERTYPE 决定。
            *typeId = protocol::C_DC_NA_1;
            object->infoByte = protocol::makeDco(close ? 2 : 1, select);
            *infoMask = 0x83;
            return true;
        case ct::SetpointNormalized:
            *typeId = protocol::C_SE_NA_1;
            if (hasEng) {
                // 反工程量换算（与 collectAnalog 的 applyPointEngineering 严格互逆）已得到规约原始 16 位码值。
                const double rounded = std::floor(rawSetting + 0.5);
                if (rounded < -32768.0 || rounded > 32767.0) {
                    return false;
                }
                object->integerValue = static_cast<qint16>(rounded);
            } else {
                // NVA = 值 × 2^15，取整到最近。范围已按约定核过，最大 1 - 2^-15 对应 32767。
                object->integerValue = static_cast<qint16>(qRound(rawSetting * 32768.0));
            }
            object->infoByte = selectBit;
            *infoMask = 0x80;
            return true;
        case ct::SetpointScaled: {
            const double rounded = std::round(rawSetting);
            if (rounded < -32768.0 || rounded > 32767.0) {
                return false;
            }
            *typeId = protocol::C_SE_NB_1;
            object->integerValue = static_cast<qint16>(rounded);
            object->infoByte = selectBit;
            *infoMask = 0x80;
            return true;
        }
        case ct::SetpointFloat:
            if (hasEng && !ct::settingInRange(ct::SetpointFloat, rawSetting)) {
                return false;
            }
            *typeId = protocol::C_SE_NC_1;
            object->realValue = static_cast<float>(rawSetting);
            object->infoByte = selectBit;
            *infoMask = 0x80;
            return true;
        case ct::RegulatingStep:
            // RCS：2 升一档（合），1 降一档（分）；急停在步调节里没有编码，拒绝。
            if (command.OPERTYPE == arp::scada::oper_type::Stop) {
                return false;
            }
            *typeId = protocol::C_RC_NA_1;
            object->infoByte = static_cast<quint8>((close ? 2 : 1) | selectBit);
            *infoMask = 0x83;
            return true;
        case ct::SinglePoint:
            *typeId = protocol::C_SC_NA_1;
            object->infoByte = protocol::makeSco(close, select);
            *infoMask = 0x81;
            return true;
        default:
            // 未知或不属于 104 规约的控制类型（如 Modbus 专属控制类型）直接拒绝，严禁退化误发 C_SC_NA_1 单点遥控。
            return false;
    }
}

bool Iec104PortChannel::sendControl(quint16 targetCommonAddress, int targetPointId,
                                    const ControlBinding& binding,
                                    const rtdb::CommandValue& command, int controlStep, quint8 cot,
                                    bool select)
{
    int typeId = 0;
    quint8 infoMask = 0;
    protocol::Iec104Object object;
    object.pointId = static_cast<quint32>(targetPointId);
    if (!buildCommand(binding, command, select, &typeId, &object, &infoMask)
        || !m_iecDriver->command(typeId, object, cot, static_cast<int>(targetCommonAddress))) {
        // 设定值超出类型范围、步调节要急停，或发不出去：不等确认，直接否定。
        completeActiveControl(arp::scada::control_result::Rejected);
        return true;
    }
    const qint64 now = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    m_pending.active = true;
    m_pending.ctrlSignalId = command.CTRLSIGNALID;
    m_pending.targetKind = static_cast<int>(command.targetKind);
    m_pending.controlStep = controlStep;
    m_pending.commonAddress = targetCommonAddress;
    m_pending.pointId = targetPointId;
    m_pending.typeId = typeId;
    m_pending.expectedInfoByte = object.infoByte;
    m_pending.infoMask = infoMask;
    m_pending.deadlineMs = now + portConfig().controlTimeoutMs;
    return true;
}

bool Iec104PortChannel::commonAddressMatches(quint16 address) const
{
    return address == protocol::kIec104BroadcastAddress || m_commonAddresses.contains(address);
}

void Iec104PortChannel::onControlTimer()
{
    if (!m_pending.active
        || static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs()) < m_pending.deadlineMs) {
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
    completeActiveControl(result);
}

void Iec104PortChannel::onControlConfirm(const protocol::Iec104Apdu& apdu)
{
    if (!m_pending.active || apdu.pointId != static_cast<quint32>(m_pending.pointId)
        || apdu.commonAddress != m_pending.commonAddress) {
        return;
    }
    const bool typeMatches = apdu.typeId == m_pending.typeId;
    const bool unknown = apdu.cot >= kCotUnknownFirst && apdu.cot <= kCotUnknownLast;
    const int expectedCot = m_pending.controlStep == arp::scada::control_phase::Cancel
                                ? kCotDeactivationConfirm
                                : kCotActivationConfirm;
    const bool isConfirm = apdu.cot == expectedCot || unknown;
    if (!typeMatches || !isConfirm) {
        return;
    }
    if (apdu.negativeConfirm || unknown) {
        m_selection.active = false;
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    // 核对回显的 S/E 位与方向位（SCS/DCS/RCS），防止错帧或未选择回执误判为成功。
    if (!apdu.hasInfoByte
        || (apdu.infoByte & m_pending.infoMask)
               != (m_pending.expectedInfoByte & m_pending.infoMask)) {
        m_selection.active = false;
        finishControl(arp::scada::control_result::Rejected);
        return;
    }
    const qint64 now = static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
    if (m_pending.controlStep == arp::scada::control_phase::Selected) {
        m_selection.active = true;
        m_selection.ctrlSignalId = m_pending.ctrlSignalId;
        m_selection.targetKind = m_pending.targetKind;
        m_selection.commonAddress = m_pending.commonAddress;
        m_selection.pointId = m_pending.pointId;
        m_selection.deadlineMs = now + portConfig().controlTimeoutMs;
    } else {
        m_selection.active = false;
    }
    finishControl(arp::scada::control_result::Success);
}

void Iec104PortChannel::onApdu(const protocol::Iec104Apdu& apdu)
{
    if (apdu.format != protocol::Iec104FormatI || apdu.error != protocol::SessionOk) {
        return;
    }
    if (!commonAddressMatches(apdu.commonAddress)) {
        return;
    }
    if (protocol::iec104IsCommand(apdu.typeId)) {
        onControlConfirm(apdu);
        return;
    }
    if (apdu.typeId == protocol::M_EI_NA_1) {
        // 子站重新初始化后断面可能全变了，按规约重新总召唤。
        logInfo(name() + QStringLiteral(" 子站初始化结束，重新总召唤"));
        onLinkUp();
        return;
    }
    if (apdu.negativeConfirm) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    ApduWriteBatch batch;
    for (int i = 0; i < apdu.objects.size(); ++i) {
        collectObject(apdu.commonAddress, apdu.typeId, apdu.cot, apdu.objects.at(i), now, &batch);
    }
    if (!batch.digitals.empty()) {
        sink()->writeDigitalBatch(batch.digitals);
    }
    if (!batch.soes.empty()) {
        sink()->writeSoeBatch(batch.soes);
    }
    if (!batch.analogs.empty()) {
        sink()->writeAnalogBatch(batch.analogs);
    }
    if (!batch.powers.empty()) {
        sink()->writePowerBatch(batch.powers);
    }
}

void Iec104PortChannel::collectObject(quint16 commonAddress, int typeId, quint8 cot,
                                      const protocol::Iec104Object& object, qint64 nowMs,
                                      ApduWriteBatch* batch)
{
    // 时标不合法（IV 置位或字段越界）时按收到时间记，值照常写。
    const qint64 timeMs =
        (object.hasTime && !object.timeInvalid) ? object.absoluteTime.toMSecsSinceEpoch() : nowMs;
    switch (typeId) {
        case protocol::M_SP_NA_1:
        case protocol::M_SP_TB_1:
        case protocol::M_DP_NA_1:
        case protocol::M_DP_TB_1:
            collectDigital(commonAddress, typeId, cot, object, timeMs, batch);
            break;
        case protocol::M_BO_NA_1:
        case protocol::M_BO_TB_1:
            collectBitstring(commonAddress, object, timeMs, batch);
            break;
        case protocol::M_ME_NA_1:
        case protocol::M_ME_NB_1:
        case protocol::M_ME_NC_1:
        case protocol::M_ME_ND_1:
        case protocol::M_ME_TD_1:
        case protocol::M_ME_TE_1:
        case protocol::M_ME_TF_1:
        case protocol::M_ST_NA_1:
        case protocol::M_ST_TB_1:
            collectAnalog(commonAddress, typeId, object, timeMs, batch);
            break;
        case protocol::M_IT_NA_1:
        case protocol::M_IT_TB_1:
            collectCounter(commonAddress, object, timeMs, batch);
            break;
        default:
            break;
    }
}

void Iec104PortChannel::collectDigital(quint16 commonAddress, int typeId, quint8 cot,
                                       const protocol::Iec104Object& object, qint64 timeMs,
                                       ApduWriteBatch* batch)
{
    const PointBinding* point =
        findPoint(static_cast<int>(commonAddress), protocol::RoleDigital,
                  static_cast<int>(object.pointId));
    if (point == nullptr) {
        return;
    }
    double value = object.infoByte & kSpiMask;
    std::int64_t status = object.infoByte & kSiqQualityMask;
    const bool doublePoint = typeId == protocol::M_DP_NA_1 || typeId == protocol::M_DP_TB_1;
    if (doublePoint) {
        const int dpi = object.infoByte & kDpiMask;
        value = dpi == kDpiOn ? 1.0 : 0.0;
        if (dpi != kDpiOn && dpi != kDpiOff) {
            status |= kQualityInvalid;
        }
    }
    rtdb::DigitalValue digital = rtdb::DigitalValue::empty();
    digital.YXSIGNALID = point->signalId;
    digital.REALVALUE = value;
    digital.STATUS = status;
    digital.CURRENTTIMETAG = timeMs;
    batch->digitals.push_back(digital);
    // 带时标的遥信变位同时进 SOE 队列；总召/组召唤（COT 20..36）返回的带时标点只刷新断面，不生成伪 SOE。
    const bool isInterrogation = (cot >= 20 && cot <= 36);
    if (!isInterrogation && (typeId == protocol::M_SP_TB_1 || typeId == protocol::M_DP_TB_1)) {
        rtdb::SoeValue soe = rtdb::SoeValue::empty();
        soe.YXSIGNALID = point->signalId;
        soe.REALVALUE = value;
        soe.STATUS = status;
        soe.CURRENTTIMETAG = timeMs;
        batch->soes.push_back(soe);
    }
}

void Iec104PortChannel::collectCounter(quint16 commonAddress, const protocol::Iec104Object& object,
                                       qint64 timeMs, ApduWriteBatch* batch)
{
    const PointBinding* point =
        findPoint(static_cast<int>(commonAddress), protocol::RolePower,
                  static_cast<int>(object.pointId));
    if (point == nullptr) {
        return;
    }
    // BCR 第 5 字节：仅提取 IV 0x80 作品质，CA(0x40)/CY(0x20) 为计度器调整/进位标志，低 5 位是顺序号。
    std::int64_t status = object.infoByte & kBcrQualityMask;
    double eng = applyPointEngineering(*point, static_cast<double>(object.counterValue));
    if (!std::isfinite(eng)) {
        eng = 0.0;
        status |= kQualityInvalid;
    }
    rtdb::PowerValue power = rtdb::PowerValue::empty();
    power.YMSIGNALID = point->signalId;
    power.REALVALUE = eng;
    power.STATUS = status;
    power.CURRENTTIMETAG = timeMs;
    batch->powers.push_back(power);
}

void Iec104PortChannel::collectBitstring(quint16 commonAddress,
                                         const protocol::Iec104Object& object, qint64 timeMs,
                                         ApduWriteBatch* batch)
{
    const std::int64_t status = object.infoByte & kQdsQualityMask;
    const quint32 bits = static_cast<quint32>(object.counterValue);
    if (const PointBinding* analog =
            findPoint(static_cast<int>(commonAddress), protocol::RoleAnalog,
                      static_cast<int>(object.pointId))) {
        rtdb::AnalogValue v = rtdb::AnalogValue::empty();
        v.YCSIGNALID = analog->signalId;
        const double eng = applyPointEngineering(*analog, static_cast<double>(bits));
        if (std::isfinite(eng)) {
            v.REALVALUE = eng;
            v.STATUS = status;
        } else {
            v.REALVALUE = 0.0;
            v.STATUS = status | kQualityInvalid;
        }
        v.CURRENTTIMETAG = timeMs;
        batch->analogs.push_back(v);
    }
    if (const PointBinding* digital =
            findPoint(static_cast<int>(commonAddress), protocol::RoleDigital,
                      static_cast<int>(object.pointId))) {
        rtdb::DigitalValue v = rtdb::DigitalValue::empty();
        v.YXSIGNALID = digital->signalId;
        v.REALVALUE = bits != 0 ? 1.0 : 0.0;
        v.STATUS = status;
        v.CURRENTTIMETAG = timeMs;
        batch->digitals.push_back(v);
    }
}

void Iec104PortChannel::collectAnalog(quint16 commonAddress, int typeId,
                                      const protocol::Iec104Object& object, qint64 timeMs,
                                      ApduWriteBatch* batch)
{
    const PointBinding* point =
        findPoint(static_cast<int>(commonAddress), protocol::RoleAnalog,
                  static_cast<int>(object.pointId));
    if (point == nullptr) {
        return;
    }
    // 归一化值（M_ME_NA_1/TD_1/ND_1）与标度化值均保留规约原始码，统一由 applyPointEngineering
    // 按 RTANALOG.SCALE/SCOPE/TIMESPARA/ADDPARA/PTORCT 换算（如满码 32768 或 4096 配在 SCOPE）；
    // 系数全为 0 时原值入库，与 scada::engineerFromRaw 及 Modbus/103/61850/CAN 口径一致。
    const double raw = object.hasReal ? static_cast<double>(object.realValue)
                                      : static_cast<double>(object.integerValue);
    const double value = applyPointEngineering(*point, raw);
    // M_ME_ND_1 没有品质字节，按有效处理；若对端发来 NaN/Inf 短浮点或换算溢出，强制置 IV 并写 0 防污染断面。
    std::int64_t status =
        typeId == protocol::M_ME_ND_1 ? 0 : (object.infoByte & kQdsQualityMask);
    rtdb::AnalogValue analog = rtdb::AnalogValue::empty();
    analog.YCSIGNALID = point->signalId;
    if (std::isfinite(raw) && std::isfinite(value)) {
        analog.REALVALUE = value;
        analog.STATUS = status;
    } else {
        analog.REALVALUE = 0.0;
        analog.STATUS = status | kQualityInvalid;
    }
    analog.CURRENTTIMETAG = timeMs;
    batch->analogs.push_back(analog);
}

}  // namespace front
}  // namespace arp
