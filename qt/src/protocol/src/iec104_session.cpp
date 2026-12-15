#include "arp/protocol/iec104_session.h"

#include "byte_util.h"

#include <cstring>
#include <utility>

namespace arp {
namespace protocol {

namespace {

const quint8 kStartByte = 0x68;
// APDU 长度字节：U、S 帧为 4，I 帧至少 4 + 6 字节 ASDU 头，最大 253。
const int kMinLength = 4;
const int kMaxLength = 253;
const int kApciSize = 6;
// 低优先级排队等发的 ASDU 上限（约 2 MB）；再多说明对端长期不确认，交给上层处理。
const int kMaxQueuedAsdu = 8192;
// 高优先级待发 ASDU 独立上限（遥控回执/镜像否定/读应答/激活确认），不受低优先级风暴挤占。
const int kMaxHighPriorityAsdu = 1024;

bool knownU(quint8 control)
{
    return control == Iec104StartDtAct || control == Iec104StartDtCon
        || control == Iec104StopDtAct || control == Iec104StopDtCon
        || control == Iec104TestFrAct || control == Iec104TestFrCon;
}

int readSequence(quint8 low, quint8 high)
{
    const int word = static_cast<int>(low) | (static_cast<int>(high) << 8);
    return (word >> 1) & 0x7FFF;
}

void appendSequence(QByteArray* out, int sequence)
{
    const quint16 word = static_cast<quint16>((sequence & 0x7FFF) << 1);
    appendByte(out, static_cast<quint8>(word & 0xFF));
    appendByte(out, static_cast<quint8>((word >> 8) & 0xFF));
}

PointRole roleOf(int typeId)
{
    switch (typeId) {
    case M_SP_NA_1:
    case M_DP_NA_1:
    case M_SP_TB_1:
    case M_DP_TB_1:
    case M_BO_NA_1:
    case M_BO_TB_1:
        return RoleDigital;
    case M_ST_NA_1:
    case M_ST_TB_1:
    case M_ME_NA_1:
    case M_ME_NB_1:
    case M_ME_NC_1:
    case M_ME_ND_1:
    case M_ME_TD_1:
    case M_ME_TE_1:
    case M_ME_TF_1:
        return RoleAnalog;
    case M_IT_NA_1:
    case M_IT_TB_1:
    case C_CI_NA_1:
        return RolePower;
    case C_SC_NA_1:
    case C_DC_NA_1:
    case C_RC_NA_1:
    case C_SC_TA_1:
    case C_DC_TA_1:
    case C_RC_TA_1:
    case C_BO_NA_1:
    case C_BO_TA_1:
        return RoleCommand;
    case C_SE_NA_1:
    case C_SE_NB_1:
    case C_SE_NC_1:
    case C_SE_TA_1:
    case C_SE_TB_1:
    case C_SE_TC_1:
        return RoleSetpoint;
    default:
        return RoleNone;
    }
}

// 把第一个信息体抄到 APDU 的单值字段。
void copyFirstObject(Iec104Apdu* apdu)
{
    if (apdu->objects.isEmpty()) {
        return;
    }
    const Iec104Object& first = apdu->objects.at(0);
    apdu->pointId = first.pointId;
    apdu->infoByte = first.infoByte;
    apdu->hasInfoByte = first.hasInfoByte;
    apdu->integerValue = first.integerValue;
    apdu->hasInteger = first.hasInteger;
    apdu->realValue = first.realValue;
    apdu->hasReal = first.hasReal;
    apdu->counterValue = first.counterValue;
    apdu->hasCounter = first.hasCounter;
    apdu->hasTime = first.hasTime;
    apdu->timeInvalid = first.timeInvalid;
    apdu->absoluteTime = first.absoluteTime;
}

}  // namespace

Iec104Apdu::Iec104Apdu()
    : error(SessionOk)
    , format(Iec104FormatI)
    , sendSeq(-1)
    , recvSeq(-1)
    , uControl(0)
    , typeId(0)
    , vsq(0)
    , cot(0)
    , originator(0)
    , negativeConfirm(false)
    , testBit(false)
    , commonAddress(0)
    , pointId(0)
    , role(RoleNone)
    , infoByte(0)
    , hasInfoByte(false)
    , integerValue(0)
    , hasInteger(false)
    , realValue(0.0f)
    , hasReal(false)
    , counterValue(0)
    , hasCounter(false)
    , hasTime(false)
    , timeInvalid(false)
    , absoluteTime()
    , asdu()
    , sequence(false)
    , objectCount(0)
    , knownType(false)
    , objects()
{
}

Iec104Session::Iec104Session(const ProtocolName& name)
    : Session(name)
    , m_commonAddress(0)
    , m_commonSet(false)
    , m_controlled(false)
    , m_stopDtPending(false)
    , m_timeSpec(Qt::UTC)
    , m_direction(Iec104Duplex)
    , m_oneWayTimeoutMs(180000)
    , m_sequenceGaps(0)
    , m_k(12)
    , m_w(8)
    , m_vs(0)
    , m_vr(0)
    , m_recvSinceAck(0)
    , m_t2Armed(false)
    , m_t2StartMs(0)
    , m_activityKnown(false)
    , m_lastActivityMs(0)
    , m_uWait(false)
    , m_uControl(0)
    , m_uFrame()
    , m_uSentAtMs(0)
    , m_uAttempts(0)
    , m_pendingI()
    , m_highHeldAsdu()
    , m_lowHeldAsdu()
    , m_apdus()
    , m_apduHead(0)
    , m_outgoing()
    , m_outgoingSides()
    , m_pendingWrites()
    , m_closeSides()
    , m_failCount(0)
    , m_standbyRx()
    , m_standbyKnown(false)
    , m_standbyWait(false)
    , m_standbySentMs(0)
    , m_standbyLastMs(0)
    , m_rx()
{
}

void Iec104Session::setCommonAddress(quint16 address)
{
    m_commonAddress = address;
    m_commonSet = true;
}

quint16 Iec104Session::commonAddress() const
{
    return m_commonAddress;
}

void Iec104Session::setControlledStation(bool controlled)
{
    m_controlled = controlled;
}

bool Iec104Session::controlledStation() const
{
    return m_controlled;
}

void Iec104Session::setTimeSpec(Qt::TimeSpec timeSpec)
{
    m_timeSpec = timeSpec == Qt::LocalTime ? Qt::LocalTime : Qt::UTC;
}

Qt::TimeSpec Iec104Session::timeSpec() const
{
    return m_timeSpec;
}

void Iec104Session::setDirection(Iec104Direction direction)
{
    m_direction = direction;
    if (direction == Iec104SendOnly) {
        // 对端不会回 STARTDT 确认，连上就算启动。
        setLinkState(LinkStateUp);
    }
}

Iec104Direction Iec104Session::direction() const
{
    return m_direction;
}

void Iec104Session::setOneWayTimeoutMs(int ms)
{
    m_oneWayTimeoutMs = ms > 0 ? ms : 180000;
}

int Iec104Session::sequenceGaps() const
{
    return m_sequenceGaps;
}

SessionError Iec104Session::setWindow(int k, int w)
{
    if (k < 1 || w < 1 || k > 32767 || w > 32767) {
        return SessionRejected;
    }
    m_k = k;
    m_w = w;
    return SessionOk;
}

int Iec104Session::sendWindow() const
{
    return m_k;
}

int Iec104Session::recvWindow() const
{
    return m_w;
}

int Iec104Session::sendSequence() const
{
    return m_vs;
}

int Iec104Session::receiveSequence() const
{
    return m_vr;
}

int Iec104Session::queuedAsduCount() const
{
    return static_cast<int>(m_highHeldAsdu.size() + m_lowHeldAsdu.size());
}

int Iec104Session::highPriorityQueuedCount() const
{
    return static_cast<int>(m_highHeldAsdu.size());
}

int Iec104Session::lowPriorityQueuedCount() const
{
    return static_cast<int>(m_lowHeldAsdu.size());
}

int Iec104Session::unackedCount() const
{
    return m_pendingI.size();
}

SessionError Iec104Session::buildU(quint8 control, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray frame;
    frame.reserve(kApciSize);
    appendByte(&frame, kStartByte);
    appendByte(&frame, 0x04);
    appendByte(&frame, control);
    appendByte(&frame, 0);
    appendByte(&frame, 0);
    appendByte(&frame, 0);
    *out = frame;
    return SessionOk;
}

SessionError Iec104Session::buildS(int recvSeq, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray frame;
    frame.reserve(kApciSize);
    appendByte(&frame, kStartByte);
    appendByte(&frame, 0x04);
    appendByte(&frame, 0x01);
    appendByte(&frame, 0x00);
    appendSequence(&frame, recvSeq);
    *out = frame;
    return SessionOk;
}

SessionError Iec104Session::buildI(int sendSeq, int recvSeq, const QByteArray& asdu, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (asdu.isEmpty() || asdu.size() + 4 > kMaxLength) {
        return SessionBadLength;
    }
    QByteArray frame;
    frame.reserve(kApciSize + asdu.size());
    appendByte(&frame, kStartByte);
    appendByte(&frame, static_cast<quint8>(4 + asdu.size()));
    appendSequence(&frame, sendSeq);
    appendSequence(&frame, recvSeq);
    frame.append(asdu);
    *out = frame;
    return SessionOk;
}

void Iec104Session::touch(qint64 nowMs)
{
    m_activityKnown = true;
    m_lastActivityMs = nowMs;
}

void Iec104Session::queueS(qint64 nowMs)
{
    Q_UNUSED(nowMs);
    QByteArray frame;
    if (buildS(m_vr, &frame) != SessionOk) {
        return;
    }
    queueFrame(frame);
    m_t2Armed = false;
    m_recvSinceAck = 0;
}

bool Iec104Session::ackValid(int recvSeq) const
{
    // N(R) 只能落在「最早未确认的 N(S)」到 V(S) 之间（含两端），按 15 位回绕计算。
    const int base = m_pendingI.isEmpty() ? m_vs : m_pendingI.at(0).ns;
    const int span = (m_vs - base) & 0x7FFF;
    const int delta = (recvSeq - base) & 0x7FFF;
    return delta <= span;
}

void Iec104Session::ackThrough(int recvSeq)
{
    if (m_pendingI.isEmpty()) {
        return;
    }
    // 未确认的 I 帧序号连续，确认到 N(R) 就是从队首去掉 N(R) - 最早序号 个。
    const int acked = (recvSeq - m_pendingI.at(0).ns) & 0x7FFF;
    m_pendingI.remove(0, qMin(acked, m_pendingI.size()));
}

SessionError Iec104Session::encodeU(quint8 control, bool activation, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!transportReady()) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (m_direction != Iec104Duplex) {
        // 单向链路上没有 U 帧：发送方不等确认，接收方从不发帧。
        setLastError(SessionRejected);
        return SessionRejected;
    }
    QByteArray frame;
    const SessionError built = buildU(control, &frame);
    if (built != SessionOk) {
        setLastError(built);
        return built;
    }
    if (activation) {
        if (m_uWait) {
            // 显式 STARTDT / STOPDT 允许抢占后台 T3 TESTFR 保活等待槽，不被周期保活误拒。
            const bool preemptTestFr =
                m_uControl == Iec104TestFrAct
                && (control == Iec104StartDtAct || control == Iec104StopDtAct);
            if (!preemptTestFr) {
                setLastError(SessionBusy);
                return SessionBusy;
            }
        }
        // STOPDT 只在已启动时有意义；TESTFR 在启动、停止状态下都可以发；连接已判断开时都不发。
        const bool allowed = control == Iec104StartDtAct
                             || (control == Iec104StopDtAct && linkState() == LinkStateUp)
                             || (control == Iec104TestFrAct && linkState() != LinkStateTimeout);
        if (!allowed) {
            setLastError(SessionRejected);
            return SessionRejected;
        }
        *out = frame;
        m_uWait = true;
        m_uControl = control;
        m_uFrame = frame;
        m_uSentAtMs = nowMs;
        m_uAttempts = 1;
        if (control == Iec104StartDtAct) {
            setLinkState(LinkStateOpening);
            // t3 从链路建立起算，对端一直不说话也能发现。
            if (!m_activityKnown) {
                touch(nowMs);
            }
        } else if (control == Iec104StopDtAct && m_recvSinceAck > 0) {
            // 停发数据前先补 S 帧确认已收 I 帧，避免受控站按 IEC 60870-5-104 等待未确认 I 帧而延迟回 STOPDT CON。
            queueS(nowMs);
        }
        setLastError(SessionOk);
        return SessionOk;
    }
    *out = frame;
    if (control == Iec104StartDtCon) {
        setLinkState(LinkStateUp);
    } else if (control == Iec104StopDtCon) {
        setLinkState(LinkStateStopped);
    }
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec104Session::encodeInformation(const QByteArray& asdu, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!transportReady() || !m_commonSet) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (linkState() != LinkStateUp || m_direction == Iec104ReceiveOnly
        || (m_uWait && m_uControl == Iec104StopDtAct)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (m_direction == Iec104Duplex && m_pendingI.size() >= m_k) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    QByteArray frame;
    const SessionError built = buildI(m_vs, m_vr, asdu, &frame);
    if (built != SessionOk) {
        setLastError(built);
        return built;
    }
    *out = frame;
    if (m_direction == Iec104SendOnly) {
        // 只发：没有确认会来，不记未确认帧，k 窗口不阻塞，t1 也无从算起。
        m_vs = (m_vs + 1) & 0x7FFF;
        setLastError(SessionOk);
        return SessionOk;
    }
    PendingI item;
    item.ns = m_vs;
    item.asdu = asdu;
    item.sentAtMs = nowMs;
    item.attempts = 1;
    m_pendingI.append(item);
    m_vs = (m_vs + 1) & 0x7FFF;
    // I 帧带着 N(R)，等于确认了已收到的全部 I 帧。
    m_recvSinceAck = 0;
    m_t2Armed = false;
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec104Session::encodeObjectAt(quint16 commonAddress, int typeId, quint8 cot,
                                           const Iec104Object& object, qint64 nowMs, QByteArray* out)
{
    if (!m_commonSet) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    // COT 字节：低 6 位传送原因，bit6 为否定确认（P/N），bit7 为测试位（kIec104CotTest）。
    if (object.pointId > 0xFFFFFFu) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    Iec104AsduBuilder builder(typeId, cot, commonAddress, false, m_timeSpec);
    if (!builder.append(object)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    return encodeInformation(builder.asdu(), nowMs, out);
}

SessionError Iec104Session::encodeObject(int typeId, quint8 cot, const Iec104Object& object,
                                         qint64 nowMs, QByteArray* out)
{
    return encodeObjectAt(m_commonAddress, typeId, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeStartDt(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104StartDtAct, true, nowMs, out);
}

SessionError Iec104Session::encodeStopDt(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104StopDtAct, true, nowMs, out);
}

SessionError Iec104Session::encodeTestFr(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104TestFrAct, true, nowMs, out);
}

SessionError Iec104Session::encodeStartDtCon(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104StartDtCon, false, nowMs, out);
}

SessionError Iec104Session::encodeStopDtCon(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104StopDtCon, false, nowMs, out);
}

SessionError Iec104Session::encodeTestFrCon(qint64 nowMs, QByteArray* out)
{
    return encodeU(Iec104TestFrCon, false, nowMs, out);
}

SessionError Iec104Session::encodeSinglePoint(quint32 pointId, quint8 siq, quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = siq;
    return encodeObject(M_SP_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeDoublePoint(quint32 pointId, quint8 diq, quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = diq;
    return encodeObject(M_DP_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeNormalized(quint32 pointId, qint16 value, quint8 qds, quint8 cot,
                                             qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.integerValue = value;
    object.infoByte = qds;
    return encodeObject(M_ME_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeScaled(quint32 pointId, qint16 value, quint8 qds, quint8 cot,
                                         qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.integerValue = value;
    object.infoByte = qds;
    return encodeObject(M_ME_NB_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeShortFloat(quint32 pointId, float value, quint8 qds, quint8 cot,
                                             qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.realValue = value;
    object.infoByte = qds;
    return encodeObject(M_ME_NC_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeIntegratedTotal(quint32 pointId, qint32 value,
                                                  quint8 sequenceQuality, quint8 cot, qint64 nowMs,
                                                  QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.counterValue = value;
    object.infoByte = sequenceQuality;
    return encodeObject(M_IT_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeSinglePointTime(quint32 pointId, quint8 siq,
                                                  const QDateTime& time, quint8 cot, qint64 nowMs,
                                                  QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = siq;
    object.absoluteTime = time;
    return encodeObject(M_SP_TB_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeSingleCommand(quint32 pointId, quint8 sco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = sco;
    return encodeObject(C_SC_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeDoubleCommand(quint32 pointId, quint8 dco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = dco;
    return encodeObject(C_DC_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeRegulatingStep(quint32 pointId, quint8 rco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.infoByte = rco;
    return encodeObject(C_RC_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeNormalizedSetpoint(quint32 pointId, qint16 value, quint8 qos,
                                                     quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.integerValue = value;
    object.infoByte = qos;
    return encodeObject(C_SE_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeScaledSetpoint(quint32 pointId, qint16 value, quint8 qos,
                                                 quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.integerValue = value;
    object.infoByte = qos;
    return encodeObject(C_SE_NB_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeShortFloatSetpoint(quint32 pointId, float value, quint8 qos,
                                                     quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    object.realValue = value;
    object.infoByte = qos;
    return encodeObject(C_SE_NC_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeGeneralInterrogation(quint8 qoi, quint8 cot, qint64 nowMs, QByteArray* out)
{
    return encodeGeneralInterrogationAt(m_commonAddress, qoi, cot, nowMs, out);
}

SessionError Iec104Session::encodeGeneralInterrogationAt(quint16 commonAddress, quint8 qoi,
                                                         quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.infoByte = qoi;
    return encodeObjectAt(commonAddress, C_IC_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeCounterInterrogation(quint8 qcc, quint8 cot, qint64 nowMs, QByteArray* out)
{
    return encodeCounterInterrogationAt(m_commonAddress, qcc, cot, nowMs, out);
}

SessionError Iec104Session::encodeCounterInterrogationAt(quint16 commonAddress, quint8 qcc,
                                                         quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.infoByte = qcc;
    return encodeObjectAt(commonAddress, C_CI_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeTimeSync(const QDateTime& time, quint8 cot, qint64 nowMs, QByteArray* out)
{
    return encodeTimeSyncAt(m_commonAddress, time, cot, nowMs, out);
}

SessionError Iec104Session::encodeTimeSyncAt(quint16 commonAddress, const QDateTime& time,
                                             quint8 cot, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.absoluteTime = time;
    return encodeObjectAt(commonAddress, C_CS_NA_1, cot, object, nowMs, out);
}

SessionError Iec104Session::encodeReadCommand(quint32 pointId, qint64 nowMs, QByteArray* out)
{
    Iec104Object object;
    object.pointId = pointId;
    return encodeObject(C_RD_NA_1, Iec104CotRequest, object, nowMs, out);
}

SessionError Iec104Session::enqueueAsdu(const QByteArray& asdu, bool highPriority, qint64 nowMs)
{
    if (!transportReady() || !m_commonSet) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (asdu.isEmpty() || asdu.size() > kIec104MaxAsdu) {
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    std::deque<QByteArray>& queue = highPriority ? m_highHeldAsdu : m_lowHeldAsdu;
    const std::size_t limit = static_cast<std::size_t>(
        highPriority ? kMaxHighPriorityAsdu : kMaxQueuedAsdu);
    if (queue.size() >= limit) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    queue.push_back(asdu);
    flushHeld(nowMs);
    return SessionOk;
}

SessionError Iec104Session::queueAsdu(const QByteArray& asdu, qint64 nowMs)
{
    return enqueueAsdu(asdu, false, nowMs);
}

SessionError Iec104Session::queueHighPriorityAsdu(const QByteArray& asdu, qint64 nowMs)
{
    return enqueueAsdu(asdu, true, nowMs);
}

void Iec104Session::flushQueued(qint64 nowMs)
{
    flushHeld(nowMs);
}

void Iec104Session::dropLowHeldByCotRange(quint8 cotFirst, quint8 cotLast)
{
    if (m_lowHeldAsdu.empty()) {
        return;
    }
    std::deque<QByteArray> kept;
    for (std::size_t i = 0; i < m_lowHeldAsdu.size(); ++i) {
        const QByteArray& asdu = m_lowHeldAsdu[i];
        if (asdu.size() >= 3) {
            const quint8 cot = static_cast<quint8>(asdu.at(2)) & 0x3F;
            if (cot >= cotFirst && cot <= cotLast) {
                continue;
            }
        }
        kept.push_back(asdu);
    }
    m_lowHeldAsdu.swap(kept);
}

void Iec104Session::dropLowHeldByTypeAndCot(quint8 typeId, quint8 cot)
{
    if (m_lowHeldAsdu.empty()) {
        return;
    }
    const quint8 targetCot = static_cast<quint8>(cot & 0x3F);
    std::deque<QByteArray> kept;
    for (std::size_t i = 0; i < m_lowHeldAsdu.size(); ++i) {
        const QByteArray& asdu = m_lowHeldAsdu[i];
        if (asdu.size() >= 3 && static_cast<quint8>(asdu.at(0)) == typeId
            && (static_cast<quint8>(asdu.at(2)) & 0x3F) == targetCot) {
            continue;
        }
        kept.push_back(asdu);
    }
    m_lowHeldAsdu.swap(kept);
}

void Iec104Session::dropLink(SessionError reason)
{
    m_stopDtPending = false;
    m_uWait = false;
    m_uFrame.clear();
    m_pendingI.clear();
    m_highHeldAsdu.clear();
    m_lowHeldAsdu.clear();
    m_t2Armed = false;
    m_recvSinceAck = 0;
    setLinkState(LinkStateTimeout);
    setLastError(reason);
}

void Iec104Session::completeStopDtIfReady()
{
    if (!m_stopDtPending || !m_pendingI.isEmpty()) {
        return;
    }
    QByteArray reply;
    if (buildU(Iec104StopDtCon, &reply) == SessionOk) {
        m_stopDtPending = false;
        queueFrame(reply);
        setLinkState(LinkStateStopped);
    }
}

void Iec104Session::failLink(qint64 nowMs, SessionError reason)
{
    ++m_failCount;
    const bool switching = dualNet().enabled() && dualNet().mode() == DualRunSwitch;
    const int failed = switching ? dualNet().active() : NetSideNone;
    QVector<YxFieldWrite> writes;
    const bool moved = failover(nowMs, &writes);
    m_pendingWrites += writes;
    if (switching) {
        // 出故障的一侧要断开重连：对端在那条连接上的序号停在旧值，不重连就会判序号错。
        m_closeSides.append(failed);
    }
    if (moved) {
        setLastError(reason);
        return;
    }
    dropLink(reason);
}

void Iec104Session::pushApdu(Iec104Apdu* apdu)
{
    // 移入队列，不拷贝信息体表和 ASDU 字节。
    m_apdus.append(std::move(*apdu));
}

void Iec104Session::parseI(const quint8* frame, int size, qint64 nowMs, Iec104Apdu* apdu)
{
    apdu->format = Iec104FormatI;
    apdu->sendSeq = readSequence(frame[2], frame[3]);
    apdu->recvSeq = readSequence(frame[4], frame[5]);
    // 序号先按 APCI 记账：N(S) 必须等于 V(R)，N(R) 必须在已发未确认的范围内，否则按规约关闭连接。
    if (apdu->sendSeq != m_vr || !ackValid(apdu->recvSeq)) {
        apdu->error = SessionUnexpected;
        failLink(nowMs, SessionUnexpected);
        return;
    }
    m_vr = (m_vr + 1) & 0x7FFF;
    ackThrough(apdu->recvSeq);
    ++m_recvSinceAck;
    if (!m_t2Armed) {
        m_t2Armed = true;
        m_t2StartMs = nowMs;
    }
    if (m_recvSinceAck >= m_w) {
        queueS(nowMs);
    }
    completeStopDtIfReady();
    // ASDU 内容解不开只影响本帧，序号照常前进，后续帧不受连累。
    decodeAsdu(frame, size, apdu);
    if (apdu->error == SessionOk && linkState() != LinkStateUp) {
        // 未启动（或已停止）时对端不该发 I 帧；序号照收，内容不用。
        apdu->error = SessionRejected;
    }
}

void Iec104Session::parseOneWayI(const quint8* frame, int size, Iec104Apdu* apdu)
{
    apdu->format = Iec104FormatI;
    apdu->sendSeq = readSequence(frame[2], frame[3]);
    apdu->recvSeq = readSequence(frame[4], frame[5]);
    // 只收：发送方从不等确认，中途重连也不会通知这边，序号只用来统计跳号。
    if (apdu->sendSeq != m_vr) {
        ++m_sequenceGaps;
    }
    m_vr = (apdu->sendSeq + 1) & 0x7FFF;
    decodeAsdu(frame, size, apdu);
}

void Iec104Session::decodeAsdu(const quint8* frame, int size, Iec104Apdu* apdu)
{
    apdu->asdu = QByteArray(reinterpret_cast<const char*>(frame + kApciSize), size - kApciSize);
    Iec104AsduHeader header;
    const SessionError decoded = decodeIec104Asdu(frame + kApciSize, size - kApciSize, m_timeSpec,
                                                  &header, &apdu->objects);
    apdu->typeId = header.typeId;
    apdu->vsq = header.vsq;
    apdu->cot = header.cot;
    apdu->negativeConfirm = header.negative;
    apdu->testBit = header.test;
    apdu->originator = header.originator;
    apdu->commonAddress = header.commonAddress;
    apdu->sequence = header.sequence;
    apdu->objectCount = header.count;
    apdu->knownType = decoded != SessionUnexpected && header.typeId != 0;
    apdu->role = roleOf(header.typeId);
    if (decoded == SessionBadLength || decoded == SessionBadFrame) {
        apdu->error = decoded;
    }
    copyFirstObject(apdu);
}

void Iec104Session::parseU(quint8 control, qint64 nowMs, Iec104Apdu* apdu)
{
    apdu->format = Iec104FormatU;
    apdu->uControl = control;
    QByteArray reply;
    switch (control) {
        case Iec104StartDtCon:
            // 只在发出过 STARTDT ACT 且在等待确认时切换状态，忽略未请求的 STARTDT CON。
            if (m_uWait && m_uControl == Iec104StartDtAct) {
                m_uWait = false;
                m_uFrame.clear();
                setLinkState(LinkStateUp);
                flushHeld(nowMs);
            } else {
                apdu->error = SessionUnexpected;
            }
            break;
        case Iec104StopDtCon:
            // 只在发出过 STOPDT ACT 且在等待确认时切换状态，忽略未请求的 STOPDT CON。
            if (m_uWait && m_uControl == Iec104StopDtAct) {
                m_uWait = false;
                m_uFrame.clear();
                setLinkState(LinkStateStopped);
            } else {
                apdu->error = SessionUnexpected;
            }
            break;
        case Iec104TestFrCon:
            if (m_uWait && m_uControl == Iec104TestFrAct) {
                m_uWait = false;
                m_uFrame.clear();
            }
            break;
        case Iec104TestFrAct:
            // 启动、停止状态都要回 TESTFR 确认，否则对端 t1 超时断开连接。
            if (buildU(Iec104TestFrCon, &reply) == SessionOk) {
                queueFrame(reply);
            }
            break;
        case Iec104StartDtAct:
            if (m_controlled && buildU(Iec104StartDtCon, &reply) == SessionOk) {
                m_stopDtPending = false;
                queueFrame(reply);
                setLinkState(LinkStateUp);
                flushHeld(nowMs);
            }
            break;
        case Iec104StopDtAct:
            if (m_controlled) {
                // 先回已收 I 帧的确认；若有已发未确认的 I 帧，按 IEC 60870-5-104 等全部被确认后再回 STOPDT CON。
                if (m_recvSinceAck > 0) {
                    queueS(nowMs);
                }
                if (m_pendingI.isEmpty()) {
                    if (buildU(Iec104StopDtCon, &reply) == SessionOk) {
                        m_stopDtPending = false;
                        queueFrame(reply);
                        setLinkState(LinkStateStopped);
                    }
                } else {
                    m_stopDtPending = true;
                }
            }
            break;
        default:
            break;
    }
}

void Iec104Session::parseApdu(const quint8* frame, int size, qint64 nowMs)
{
    Iec104Apdu apdu;
    const quint8 c0 = frame[2];
    if (m_direction == Iec104ReceiveOnly) {
        // 只收：收到任何帧都说明链路通着；U、S 帧不回也不处理。
        setLinkState(LinkStateUp);
        if ((c0 & 0x01) == 0 && size > kApciSize) {
            parseOneWayI(frame, size, &apdu);
        } else {
            apdu.format = (c0 & 0x03) == 0x01 ? Iec104FormatS : Iec104FormatU;
            apdu.uControl = apdu.format == Iec104FormatU ? c0 : 0;
        }
        pushApdu(&apdu);
        return;
    }
    const quint8 c1 = frame[3];
    const quint8 c2 = frame[4];
    const quint8 c3 = frame[5];
    if ((c0 & 0x01) == 0) {
        if (size < kApciSize + 1 || (c2 & 0x01) != 0) {
            apdu.format = Iec104FormatI;
            apdu.error = size < kApciSize + 1 ? SessionBadLength : SessionBadFrame;
        } else {
            parseI(frame, size, nowMs, &apdu);
        }
    } else if ((c0 & 0x03) == 0x01) {
        apdu.format = Iec104FormatS;
        if (size != kApciSize || c0 != 0x01 || c1 != 0x00 || (c2 & 0x01) != 0) {
            apdu.error = SessionBadFrame;
        } else {
            apdu.recvSeq = readSequence(c2, c3);
            if (!ackValid(apdu.recvSeq)) {
                apdu.error = SessionUnexpected;
                failLink(nowMs, SessionUnexpected);
            } else {
                ackThrough(apdu.recvSeq);
                completeStopDtIfReady();
                flushHeld(nowMs);
            }
        }
    } else {
        apdu.format = Iec104FormatU;
        if (size != kApciSize || c1 != 0 || c2 != 0 || c3 != 0 || !knownU(c0)) {
            apdu.error = SessionBadFrame;
        } else {
            parseU(c0, nowMs, &apdu);
        }
    }
    pushApdu(&apdu);
}

bool Iec104Session::switchingDual() const
{
    return dualNet().enabled() && dualNet().mode() == DualRunSwitch;
}

// 备用侧收到的字节：只认 TESTFR 确认（监视结果）和对端的 TESTFR 激活（回确认），其他不解释。
void Iec104Session::feedStandby(const QByteArray& bytes, qint64 nowMs, int netSide)
{
    m_standbyRx.append(bytes);
    const quint8* data = reinterpret_cast<const quint8*>(m_standbyRx.constData());
    const int size = m_standbyRx.size();
    int pos = 0;
    while (pos < size) {
        if (data[pos] != kStartByte
            || (size - pos >= 2 && (data[pos + 1] < kMinLength || data[pos + 1] > kMaxLength))) {
            ++pos;
            continue;
        }
        if (size - pos < 2 || size - pos < 2 + data[pos + 1]) {
            break;
        }
        const int length = data[pos + 1];
        const bool validU = length == 4 && data[pos + 3] == 0 && data[pos + 4] == 0
                            && data[pos + 5] == 0;
        if (validU && data[pos + 2] == Iec104TestFrCon) {
            if (m_standbyWait) {
                m_standbyWait = false;
            }
            m_standbyLastMs = nowMs;
        } else if (validU && data[pos + 2] == Iec104TestFrAct) {
            QByteArray reply;
            buildU(Iec104TestFrCon, &reply);
            m_outgoing.append(reply);
            m_outgoingSides.append(netSide);
            m_standbyLastMs = nowMs;
        }
        pos += 2 + length;
    }
    if (pos >= size) {
        m_standbyRx.clear();
    } else if (pos > 0) {
        m_standbyRx.remove(0, pos);
    }
}

void Iec104Session::superviseStandby(qint64 nowMs)
{
    if (!switchingDual()) {
        return;
    }
    const int standby = DualNetPath::other(dualNet().active());
    if (!dualNet().sideUp(standby)) {
        m_standbyKnown = false;
        m_standbyWait = false;
        m_standbyRx.clear();
        return;
    }
    const TimeoutConfig& timing = timeoutConfig();
    if (!m_standbyKnown) {
        m_standbyKnown = true;
        m_standbyLastMs = nowMs;
    }
    if (m_standbyWait && deadlineReached(nowMs, m_standbySentMs, timing.ackTimeoutMs)) {
        // 备用侧测试帧 t1 内没有确认：判备用侧故障，回写通道状态，要求上层断开重连。
        dualNetPath().markDown(standby);
        m_pendingWrites += dualNetPath().takeWrites();
        m_closeSides.append(standby);
        m_standbyKnown = false;
        m_standbyWait = false;
        m_standbyRx.clear();
        return;
    }
    if (!m_standbyWait && deadlineReached(nowMs, m_standbyLastMs, timing.idleTimeoutMs)) {
        QByteArray test;
        buildU(Iec104TestFrAct, &test);
        m_outgoing.append(test);
        m_outgoingSides.append(standby);
        m_standbyWait = true;
        m_standbySentMs = nowMs;
        m_standbyLastMs = nowMs;
    }
}

SessionError Iec104Session::feed(const QByteArray& bytes, qint64 nowMs, int netSide)
{
    // 双网切换方式下备用侧（仍连着）的字节只用于 TESTFR 监视。
    if (m_direction == Iec104Duplex && switchingDual() && netSide != NetSideNone
        && netSide != dualNet().active() && dualNet().sideUp(netSide)) {
        feedStandby(bytes, nowMs, netSide);
        setLastError(SessionOk);
        return SessionOk;
    }
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (m_direction == Iec104SendOnly) {
        // 只发：反方向不该有应用层报文（隔离装置也不会放过来），收到的字节一律丢弃。
        m_rx.clear();
        setLastError(SessionOk);
        return SessionOk;
    }
    if (linkState() == LinkStateTimeout) {
        // 连接已判断开，等上层重连换新会话；残留字节不再解释。
        m_rx.clear();
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (!bytes.isEmpty()) {
        m_rx.append(bytes);
    }
    const quint8* data = reinterpret_cast<const quint8*>(m_rx.constData());
    const int size = m_rx.size();
    int pos = 0;
    SessionError status = SessionOk;
    while (pos < size) {
        if (data[pos] != kStartByte) {
            // 垃圾字节：直接找下一个启动字符，不逐字节删除。
            const void* next = std::memchr(data + pos, kStartByte, static_cast<size_t>(size - pos));
            if (next == 0) {
                pos = size;
                break;
            }
            pos = static_cast<int>(static_cast<const quint8*>(next) - data);
            continue;
        }
        if (size - pos < 2) {
            status = SessionNeedMore;
            break;
        }
        const int length = data[pos + 1];
        if (length < kMinLength || length > kMaxLength) {
            ++pos;
            continue;
        }
        if (size - pos < 2 + length) {
            status = SessionNeedMore;
            break;
        }
        touch(nowMs);
        const int failures = m_failCount;
        parseApdu(data + pos, 2 + length, nowMs);
        pos += 2 + length;
        if (m_failCount != failures) {
            // 序号错已判这条连接坏了（关闭或已切到备用侧），后面的字节属于坏连接，丢弃。
            pos = size;
            status = SessionUnexpected;
            break;
        }
    }
    // 剩下的最多是一帧的前半截（不超过 255 字节），一次性移走已处理部分。
    if (pos >= size) {
        m_rx.clear();
    } else if (pos > 0) {
        m_rx.remove(0, pos);
    }
    setLastError(status);
    return status;
}

bool Iec104Session::takeApdu(Iec104Apdu* out)
{
    if (out == 0 || m_apduHead >= m_apdus.size()) {
        return false;
    }
    *out = std::move(m_apdus[m_apduHead]);
    ++m_apduHead;
    if (m_apduHead >= m_apdus.size()) {
        m_apdus.clear();
        m_apduHead = 0;
    }
    return true;
}

void Iec104Session::queueFrame(const QByteArray& frame)
{
    const QVector<int> sides = dualNet().transmitSides();
    if (sides.isEmpty()) {
        m_outgoing.append(frame);
        m_outgoingSides.append(NetSideNone);
        return;
    }
    for (int i = 0; i < sides.size(); ++i) {
        m_outgoing.append(frame);
        m_outgoingSides.append(sides.at(i));
    }
}

void Iec104Session::drainOutgoing(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != 0) {
        *frames = m_outgoing;
    }
    if (sides != 0) {
        *sides = m_outgoingSides;
    }
    m_outgoing.clear();
    m_outgoingSides.clear();
}

void Iec104Session::flushHeld(qint64 nowMs)
{
    if ((m_highHeldAsdu.empty() && m_lowHeldAsdu.empty()) || linkState() != LinkStateUp
        || m_stopDtPending || (m_uWait && m_uControl == Iec104StopDtAct)) {
        return;
    }
    // 严格先排空高优先级队列（遥控回执、镜像否定、读命令应答、召唤激活确认），再排低优先级数据队列。
    while (!m_highHeldAsdu.empty()
           && (m_direction == Iec104SendOnly || m_pendingI.size() < m_k)) {
        QByteArray frame;
        if (encodeInformation(m_highHeldAsdu.front(), nowMs, &frame) != SessionOk) {
            return;
        }
        queueFrame(frame);
        m_highHeldAsdu.pop_front();
    }
    while (!m_lowHeldAsdu.empty()
           && (m_direction == Iec104SendOnly || m_pendingI.size() < m_k)) {
        QByteArray frame;
        if (encodeInformation(m_lowHeldAsdu.front(), nowMs, &frame) != SessionOk) {
            return;
        }
        queueFrame(frame);
        m_lowHeldAsdu.pop_front();
    }
}

bool Iec104Session::failover(qint64 nowMs, QVector<YxFieldWrite>* writes)
{
    if (!dualNet().enabled() || dualNet().mode() != DualRunSwitch) {
        return false;
    }
    const int failed = dualNet().active();
    const int standby = DualNetPath::other(failed);
    const bool standbyUp = dualNet().sideUp(standby);
    // 切网后按新连接重发：监视方向的数据和召唤照发；命令不重发，对端可能已经执行过，由上层按超时处理。
    std::deque<QByteArray> highHeld;
    std::deque<QByteArray> lowHeld;
    if (standbyUp) {
        for (int i = 0; i < m_pendingI.size(); ++i) {
            const QByteArray& asdu = m_pendingI.at(i).asdu;
            if (asdu.isEmpty()) {
                continue;
            }
            const quint8 typeId = static_cast<quint8>(asdu.at(0));
            // 切网已经历 t1 超时，滞留的旧对时帧（C_CS_NA_1）时间戳已过期，绝不重发以免改偏装置时钟。
            if (typeId == C_CS_NA_1) {
                continue;
            }
            if (iec104IsCommand(typeId)) {
                if (m_controlled) {
                    highHeld.push_back(asdu);
                }
            } else {
                lowHeld.push_back(asdu);
            }
        }
        for (std::size_t i = 0; i < m_highHeldAsdu.size(); ++i) {
            const QByteArray& asdu = m_highHeldAsdu[i];
            if (asdu.isEmpty()) {
                continue;
            }
            const quint8 typeId = static_cast<quint8>(asdu.at(0));
            if (typeId != C_CS_NA_1 && (m_controlled || !iec104IsCommand(typeId))) {
                highHeld.push_back(asdu);
            }
        }
        for (std::size_t i = 0; i < m_lowHeldAsdu.size(); ++i) {
            const QByteArray& asdu = m_lowHeldAsdu[i];
            if (!asdu.isEmpty() && static_cast<quint8>(asdu.at(0)) != C_CS_NA_1) {
                lowHeld.push_back(asdu);
            }
        }
    }
    dualNetPath().markDown(failed);
    if (writes != 0) {
        *writes = dualNetPath().takeWrites();
    }
    // 工作侧换了，备用侧监视重新开始（出故障的一侧重连上来后成为新的备用侧）。
    m_standbyKnown = false;
    m_standbyWait = false;
    m_standbyRx.clear();
    m_stopDtPending = false;
    m_pendingI.clear();
    m_uWait = false;
    m_uFrame.clear();
    if (!standbyUp) {
        m_highHeldAsdu.clear();
        m_lowHeldAsdu.clear();
        return false;
    }
    m_highHeldAsdu.swap(highHeld);
    m_lowHeldAsdu.swap(lowHeld);
    m_vs = 0;
    m_vr = 0;
    m_recvSinceAck = 0;
    m_t2Armed = false;
    QByteArray start;
    if (buildU(Iec104StartDtAct, &start) != SessionOk) {
        return false;
    }
    m_uWait = true;
    m_uControl = Iec104StartDtAct;
    m_uFrame = start;
    m_uSentAtMs = nowMs;
    m_uAttempts = 1;
    setLinkState(LinkStateOpening);
    queueFrame(start);
    touch(nowMs);
    return true;
}

QVector<QByteArray> Iec104Session::pullOutgoing()
{
    QVector<QByteArray> pending;
    drainOutgoing(&pending, 0);
    return pending;
}

void Iec104Session::takeOutgoing(QVector<QByteArray>* frames, QVector<int>* sides)
{
    drainOutgoing(frames, sides);
}

bool Iec104Session::hasOutstanding() const
{
    return m_uWait || !m_pendingI.isEmpty();
}

void Iec104Session::takeImmediateActions(QVector<YxFieldWrite>* writes, QVector<int>* closeSides)
{
    if (writes != 0) {
        *writes = m_pendingWrites;
    }
    m_pendingWrites.clear();
    if (closeSides != 0) {
        *closeSides = m_closeSides;
    }
    m_closeSides.clear();
}

SessionTick Iec104Session::onTick(qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    const TimeoutConfig& timing = timeoutConfig();
    if (m_direction != Iec104Duplex) {
        // 单向链路不用 t1、t2、t3。只收方式下连接就绪起算静默计时，太久收不到帧报通信中断。
        if (m_direction == Iec104ReceiveOnly) {
            if (!m_activityKnown && transportReady()) {
                touch(nowMs);
            } else if (m_activityKnown
                       && deadlineReached(nowMs, m_lastActivityMs, m_oneWayTimeoutMs)) {
                if (linkState() == LinkStateUp) {
                    setLinkState(LinkStateDown);
                }
                setLastError(SessionTimeout);
                tick.error = SessionTimeout;
            }
        }
        flushHeld(nowMs);
        drainOutgoing(&tick.sendFrames, &tick.netSides);
        tick.linkState = linkState();
        return tick;
    }
    if (linkState() != LinkStateTimeout) {
        // t1：U 帧激活或最早的未确认 I 帧超时，按规约关闭连接（双网切换方式下切到备用侧）。
        const bool uExpired = m_uWait && deadlineReached(nowMs, m_uSentAtMs, timing.ackTimeoutMs);
        const bool iExpired
            = !m_pendingI.isEmpty()
              && deadlineReached(nowMs, m_pendingI.at(0).sentAtMs, timing.ackTimeoutMs);
        if (uExpired || iExpired) {
            // 半截帧属于出故障的连接，不能拼到新连接的字节前面。
            m_rx.clear();
            failLink(nowMs, SessionRetryExceeded);
            if (linkState() == LinkStateTimeout) {
                tick.error = SessionRetryExceeded;
            }
        }
    }
    superviseStandby(nowMs);
    const LinkState state = linkState();
    if (state != LinkStateTimeout) {
        // t2：收到的 I 帧最迟 t2 内用 S 帧确认，与是否在等 U 帧确认无关。
        if (m_t2Armed && deadlineReached(nowMs, m_t2StartMs, timing.ackDelayMs)) {
            queueS(nowMs);
        }
        flushHeld(nowMs);
        // t3：长时间没收到任何帧就发 TESTFR，启动和停止状态都发；子站新连接初始未收帧时也登记首拍时基防静默死连。
        if (m_controlled && state == LinkStateDown && !m_activityKnown) {
            touch(nowMs);
        }
        const bool testable = state == LinkStateUp || state == LinkStateStopped
                              || (m_controlled && state == LinkStateDown);
        if (testable && !m_uWait && m_activityKnown
            && deadlineReached(nowMs, m_lastActivityMs, timing.idleTimeoutMs)) {
            QByteArray frame;
            if (encodeTestFr(nowMs, &frame) == SessionOk) {
                queueFrame(frame);
            }
        }
    }
    drainOutgoing(&tick.sendFrames, &tick.netSides);
    tick.yxWrites = m_pendingWrites;
    m_pendingWrites.clear();
    tick.closeSides = m_closeSides;
    m_closeSides.clear();
    tick.linkState = linkState();
    return tick;
}

SessionTick Iec104Session::notePathDown(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    tick.linkState = linkState();
    if (!dualNet().enabled() || (netSide != NetSideA && netSide != NetSideB)) {
        setLastError(SessionRejected);
        tick.error = SessionRejected;
        return tick;
    }
    if (dualNet().mode() == DualRunSwitch && netSide == dualNet().active()) {
        m_rx.clear();
        if (!failover(nowMs, &tick.yxWrites)) {
            dropLink(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
        }
        drainOutgoing(&tick.sendFrames, &tick.netSides);
        tick.linkState = linkState();
        return tick;
    }
    dualNetPath().markDown(netSide);
    tick.yxWrites = dualNetPath().takeWrites();
    if (!dualNet().hasUpSide()) {
        dropLink(SessionRetryExceeded);
        tick.error = SessionRetryExceeded;
        tick.linkState = linkState();
        return tick;
    }
    if (dualNet().mode() == DualRunSwitch) {
        // 断开的是备用侧：工作侧照常，不重发。
        tick.linkState = linkState();
        return tick;
    }
    if (m_uWait) {
        queueFrame(m_uFrame);
        m_uSentAtMs = nowMs;
    } else if (!m_pendingI.isEmpty()) {
        QByteArray frame;
        if (buildI(m_pendingI[0].ns, m_vr, m_pendingI[0].asdu, &frame) == SessionOk) {
            queueFrame(frame);
            m_pendingI[0].sentAtMs = nowMs;
        }
    }
    drainOutgoing(&tick.sendFrames, &tick.netSides);
    tick.linkState = linkState();
    return tick;
}

}  // namespace protocol
}  // namespace arp
