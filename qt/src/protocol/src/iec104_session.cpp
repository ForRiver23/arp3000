#include "arp/protocol/iec104_session.h"

#include "byte_util.h"

#include <cstring>

namespace arp {
namespace protocol {

namespace {

static_assert(sizeof(float) == 4, "IEC 60870-5-104 short float is 32 bits");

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

int elementSize(int typeId)
{
    switch (typeId) {
    case M_SP_NA_1:
    case M_DP_NA_1:
    case C_SC_NA_1:
    case C_DC_NA_1:
    case C_IC_NA_1:
        return 1;
    case M_ME_NA_1:
    case M_ME_NB_1:
        return 3;
    case M_ME_NC_1:
    case C_SE_NC_1:
    case M_IT_NA_1:
        return 5;
    case M_SP_TB_1:
        return 8;
    case C_CS_NA_1:
        return 7;
    case C_RC_NA_1:
    case C_CI_NA_1:
        return 1;
    case C_SE_NA_1:
    case C_SE_NB_1:
        return 3;
    default:
        return -1;
    }
}

SessionError writeHeader(QByteArray* asdu, quint16 commonAddress, bool commonSet, quint8 typeId, quint8 cot, quint32 pointId, bool checkPoint)
{
    if (!commonSet) {
        return SessionNotConfigured;
    }
    // COT 字节 7 位：bit6 为否定确认（P/N），bit7 为测试位，其余 6 位是传送原因。
    if (cot > 0x7F) {
        return SessionRejected;
    }
    if (checkPoint && pointId > 0xFFFFFFu) {
        return SessionRejected;
    }
    appendByte(asdu, typeId);
    appendByte(asdu, 1);
    appendByte(asdu, cot);
    appendByte(asdu, 0);
    appendU16le(asdu, commonAddress);
    appendByte(asdu, static_cast<quint8>(pointId & 0xFF));
    appendByte(asdu, static_cast<quint8>((pointId >> 8) & 0xFF));
    appendByte(asdu, static_cast<quint8>((pointId >> 16) & 0xFF));
    return SessionOk;
}

void parseInformation(Iec104Apdu* apdu)
{
    const QByteArray& asdu = apdu->asdu;
    if (asdu.size() < 6) {
        apdu->error = SessionBadLength;
        return;
    }
    apdu->typeId = at8(asdu, 0);
    apdu->vsq = at8(asdu, 1);
    apdu->cot = static_cast<quint8>(at8(asdu, 2) & 0x3F);
    apdu->negativeConfirm = (at8(asdu, 2) & 0x40) != 0;
    apdu->testBit = (at8(asdu, 2) & 0x80) != 0;
    apdu->originator = at8(asdu, 3);
    const quint8 ca[2] = {at8(asdu, 4), at8(asdu, 5)};
    apdu->commonAddress = readU16le(ca);
    if ((apdu->vsq & 0x7F) < 1) {
        apdu->error = SessionBadLength;
        return;
    }
    const int elem = elementSize(apdu->typeId);
    if (elem < 0) {
        return;
    }
    if (asdu.size() < 9 + elem) {
        apdu->error = SessionBadLength;
        return;
    }
    const quint8 ioa[3] = {at8(asdu, 6), at8(asdu, 7), at8(asdu, 8)};
    apdu->pointId = readU24le(ioa);
    const int base = 9;
    switch (apdu->typeId) {
    case M_SP_NA_1:
    case M_DP_NA_1:
        apdu->role = RoleDigital;
        apdu->infoByte = at8(asdu, base);
        apdu->hasInfoByte = true;
        break;
    case M_SP_TB_1: {
        apdu->role = RoleDigital;
        apdu->infoByte = at8(asdu, base);
        apdu->hasInfoByte = true;
        quint8 cp56[7];
        for (int i = 0; i < 7; ++i) {
            cp56[i] = at8(asdu, base + 1 + i);
        }
        const SessionError timeError = decodeCp56(cp56, &apdu->absoluteTime, 0);
        if (timeError != SessionOk) {
            apdu->error = timeError;
            return;
        }
        apdu->hasTime = true;
        break;
    }
    case M_ME_NA_1:
    case M_ME_NB_1: {
        apdu->role = RoleAnalog;
        const quint8 raw[2] = {at8(asdu, base), at8(asdu, base + 1)};
        apdu->integerValue = static_cast<qint16>(readU16le(raw));
        apdu->hasInteger = true;
        apdu->infoByte = at8(asdu, base + 2);
        apdu->hasInfoByte = true;
        break;
    }
    case M_ME_NC_1: {
        apdu->role = RoleAnalog;
        const quint32 bits = static_cast<quint32>(at8(asdu, base))
            | (static_cast<quint32>(at8(asdu, base + 1)) << 8)
            | (static_cast<quint32>(at8(asdu, base + 2)) << 16)
            | (static_cast<quint32>(at8(asdu, base + 3)) << 24);
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        apdu->realValue = value;
        apdu->hasReal = true;
        apdu->infoByte = at8(asdu, base + 4);
        apdu->hasInfoByte = true;
        break;
    }
    case C_SC_NA_1:
    case C_DC_NA_1:
    case C_RC_NA_1:
        apdu->role = RoleCommand;
        apdu->infoByte = at8(asdu, base);
        apdu->hasInfoByte = true;
        break;
    case C_SE_NA_1:
    case C_SE_NB_1: {
        apdu->role = RoleSetpoint;
        const quint8 raw[2] = {at8(asdu, base), at8(asdu, base + 1)};
        apdu->integerValue = static_cast<qint16>(readU16le(raw));
        apdu->hasInteger = true;
        apdu->infoByte = at8(asdu, base + 2);
        apdu->hasInfoByte = true;
        break;
    }
    case C_SE_NC_1: {
        apdu->role = RoleSetpoint;
        const quint32 bits = static_cast<quint32>(at8(asdu, base))
            | (static_cast<quint32>(at8(asdu, base + 1)) << 8)
            | (static_cast<quint32>(at8(asdu, base + 2)) << 16)
            | (static_cast<quint32>(at8(asdu, base + 3)) << 24);
        float value = 0.0f;
        std::memcpy(&value, &bits, sizeof(value));
        apdu->realValue = value;
        apdu->hasReal = true;
        apdu->infoByte = at8(asdu, base + 4);
        apdu->hasInfoByte = true;
        break;
    }
    case M_IT_NA_1: {
        apdu->role = RolePower;
        const quint32 bits = static_cast<quint32>(at8(asdu, base))
            | (static_cast<quint32>(at8(asdu, base + 1)) << 8)
            | (static_cast<quint32>(at8(asdu, base + 2)) << 16)
            | (static_cast<quint32>(at8(asdu, base + 3)) << 24);
        apdu->counterValue = static_cast<qint32>(bits);
        apdu->hasCounter = true;
        apdu->infoByte = at8(asdu, base + 4);
        apdu->hasInfoByte = true;
        break;
    }
    case C_IC_NA_1:
    case C_CI_NA_1:
        apdu->role = apdu->typeId == C_CI_NA_1 ? RolePower : RoleNone;
        apdu->infoByte = at8(asdu, base);
        apdu->hasInfoByte = true;
        break;
    case C_CS_NA_1: {
        apdu->role = RoleNone;
        quint8 cp56[7];
        for (int i = 0; i < 7; ++i) {
            cp56[i] = at8(asdu, base + i);
        }
        const SessionError timeError = decodeCp56(cp56, &apdu->absoluteTime, 0);
        if (timeError != SessionOk) {
            apdu->error = timeError;
            return;
        }
        apdu->hasTime = true;
        break;
    }
    default:
        break;
    }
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
    , absoluteTime()
    , asdu()
{
}

Iec104Session::Iec104Session(const ProtocolName& name)
    : Session(name)
    , m_commonAddress(0)
    , m_commonSet(false)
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
    , m_apdus()
    , m_outgoing()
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

SessionError Iec104Session::checkPoint(quint32 pointId) const
{
    if (!m_commonSet) {
        return SessionNotConfigured;
    }
    if (pointId > 0xFFFFFFu) {
        return SessionRejected;
    }
    return SessionOk;
}

SessionError Iec104Session::buildU(quint8 control, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray frame;
    appendByte(&frame, 0x68);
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
    appendByte(&frame, 0x68);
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
    if (asdu.isEmpty() || asdu.size() + 4 > 253) {
        return SessionBadLength;
    }
    QByteArray frame;
    appendByte(&frame, 0x68);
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
    QByteArray frame;
    if (buildS(m_vr, &frame) != SessionOk) {
        return;
    }
    queueFrame(frame);
    m_t2Armed = false;
    m_recvSinceAck = 0;
    touch(nowMs);
}

void Iec104Session::ackThrough(int recvSeq)
{
    QVector<PendingI> keep;
    for (int i = 0; i < m_pendingI.size(); ++i) {
        const int delta = (recvSeq - m_pendingI.at(i).ns) & 0x7FFF;
        if (delta > 0 && delta < 0x4000) {
            continue;
        }
        keep.append(m_pendingI.at(i));
    }
    m_pendingI = keep;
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
    QByteArray frame;
    const SessionError built = buildU(control, &frame);
    if (built != SessionOk) {
        setLastError(built);
        return built;
    }
    if (activation) {
        if (m_uWait) {
            setLastError(SessionBusy);
            return SessionBusy;
        }
        if (control != Iec104StartDtAct && linkState() != LinkStateUp) {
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
        }
        touch(nowMs);
        setLastError(SessionOk);
        return SessionOk;
    }
    *out = frame;
    touch(nowMs);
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
    if (linkState() != LinkStateUp) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (m_pendingI.size() >= m_k) {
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
    PendingI item;
    item.ns = m_vs;
    item.asdu = asdu;
    item.sentAtMs = nowMs;
    item.attempts = 1;
    m_pendingI.append(item);
    m_vs = (m_vs + 1) & 0x7FFF;
    m_recvSinceAck = 0;
    m_t2Armed = false;
    touch(nowMs);
    setLastError(SessionOk);
    return SessionOk;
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
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_SP_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, siq);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeDoublePoint(quint32 pointId, quint8 diq, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_DP_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, diq);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeNormalized(quint32 pointId, qint16 value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_ME_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendU16le(&asdu, static_cast<quint16>(value));
    appendByte(&asdu, qds);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeScaled(quint32 pointId, qint16 value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_ME_NB_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendU16le(&asdu, static_cast<quint16>(value));
    appendByte(&asdu, qds);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeShortFloat(quint32 pointId, float value, quint8 qds, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_ME_NC_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    appendByte(&asdu, static_cast<quint8>(bits & 0xFF));
    appendByte(&asdu, static_cast<quint8>((bits >> 8) & 0xFF));
    appendByte(&asdu, static_cast<quint8>((bits >> 16) & 0xFF));
    appendByte(&asdu, static_cast<quint8>((bits >> 24) & 0xFF));
    appendByte(&asdu, qds);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeIntegratedTotal(quint32 pointId, qint32 value, quint8 sequenceQuality, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_IT_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendU32le(&asdu, static_cast<quint32>(value));
    appendByte(&asdu, sequenceQuality);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeSinglePointTime(quint32 pointId, quint8 siq, const QDateTime& time, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    quint8 cp56[7];
    const SessionError timeError = encodeCp56(time, cp56);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, M_SP_TB_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, siq);
    for (int i = 0; i < 7; ++i) {
        appendByte(&asdu, cp56[i]);
    }
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeSingleCommand(quint32 pointId, quint8 sco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_SC_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, sco);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeDoubleCommand(quint32 pointId, quint8 dco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_DC_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, dco);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeRegulatingStep(quint32 pointId, quint8 rco, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_RC_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, rco);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeNormalizedSetpoint(quint32 pointId, qint16 value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_SE_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendU16le(&asdu, static_cast<quint16>(value));
    appendByte(&asdu, qos);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeScaledSetpoint(quint32 pointId, qint16 value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_SE_NB_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendU16le(&asdu, static_cast<quint16>(value));
    appendByte(&asdu, qos);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeShortFloatSetpoint(quint32 pointId, float value, quint8 qos, quint8 cot, qint64 nowMs, QByteArray* out)
{
    const SessionError point = checkPoint(pointId);
    if (point != SessionOk) {
        setLastError(point);
        return point;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_SE_NC_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    quint32 bits = 0;
    std::memcpy(&bits, &value, sizeof(bits));
    appendU32le(&asdu, bits);
    appendByte(&asdu, qos);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeGeneralInterrogation(quint8 qoi, quint8 cot, qint64 nowMs, QByteArray* out)
{
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_IC_NA_1, cot, 0, false);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, qoi);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeCounterInterrogation(quint8 qcc, quint8 cot, qint64 nowMs, QByteArray* out)
{
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_CI_NA_1, cot, 0, false);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, qcc);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeTimeSync(const QDateTime& time, quint8 cot, qint64 nowMs, QByteArray* out)
{
    quint8 cp56[7];
    const SessionError timeError = encodeCp56(time, cp56);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, m_commonAddress, m_commonSet, C_CS_NA_1, cot, 0, false);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    for (int i = 0; i < 7; ++i) {
        appendByte(&asdu, cp56[i]);
    }
    return encodeInformation(asdu, nowMs, out);
}

void Iec104Session::parseApdu(const QByteArray& frame, qint64 nowMs)
{
    Iec104Apdu apdu;
    if (frame.size() < 6 || at8(frame, 0) != 0x68) {
        apdu.error = SessionBadFrame;
    } else {
        const int length = at8(frame, 1);
        const quint8 c0 = at8(frame, 2);
        const quint8 c1 = at8(frame, 3);
        const quint8 c2 = at8(frame, 4);
        const quint8 c3 = at8(frame, 5);
        if ((c0 & 0x01) == 0) {
            apdu.format = Iec104FormatI;
            apdu.sendSeq = readSequence(c0, c1);
            apdu.recvSeq = readSequence(c2, c3);
            if (length < 5 || frame.size() != 2 + length) {
                apdu.error = SessionBadLength;
            } else {
                apdu.asdu = frame.mid(6, length - 4);
                parseInformation(&apdu);
                const bool sequenceOk = linkState() == LinkStateUp && apdu.sendSeq == m_vr;
                if (apdu.error == SessionOk && !sequenceOk) {
                    apdu.error = SessionUnexpected;
                }
                if (apdu.error == SessionOk) {
                    m_vr = (m_vr + 1) & 0x7FFF;
                    ackThrough(apdu.recvSeq);
                    ++m_recvSinceAck;
                    if (!m_t2Armed) {
                        m_t2Armed = true;
                        m_t2StartMs = nowMs;
                    }
                    if (m_recvSinceAck >= m_w) {
                        queueS(nowMs);
                    }
                    touch(nowMs);
                }
            }
        } else if ((c0 & 0x03) == 0x01) {
            apdu.format = Iec104FormatS;
            apdu.sendSeq = -1;
            if (length != 4 || c0 != 0x01 || c1 != 0x00) {
                apdu.error = SessionBadFrame;
            } else {
                apdu.recvSeq = readSequence(c2, c3);
                ackThrough(apdu.recvSeq);
                touch(nowMs);
            }
        } else {
            apdu.format = Iec104FormatU;
            apdu.sendSeq = -1;
            apdu.recvSeq = -1;
            if (length != 4 || c1 != 0 || c2 != 0 || c3 != 0 || !knownU(c0)) {
                apdu.error = SessionBadFrame;
            } else {
                apdu.uControl = c0;
                if (c0 == Iec104StartDtCon) {
                    if (m_uWait && m_uControl == Iec104StartDtAct) {
                        m_uWait = false;
                        m_uFrame.clear();
                    }
                    setLinkState(LinkStateUp);
                    flushHeld(nowMs);
                } else if (c0 == Iec104StopDtCon) {
                    if (m_uWait && m_uControl == Iec104StopDtAct) {
                        m_uWait = false;
                        m_uFrame.clear();
                    }
                    setLinkState(LinkStateStopped);
                } else if (c0 == Iec104TestFrCon) {
                    if (m_uWait && m_uControl == Iec104TestFrAct) {
                        m_uWait = false;
                        m_uFrame.clear();
                    }
                } else if (c0 == Iec104TestFrAct && linkState() == LinkStateUp) {
                    QByteArray confirm;
                    if (buildU(Iec104TestFrCon, &confirm) == SessionOk) {
                        queueFrame(confirm);
                    }
                }
                touch(nowMs);
            }
        }
    }
    if (m_apdus.size() >= 32) {
        m_apdus.remove(0);
    }
    m_apdus.append(apdu);
}

SessionError Iec104Session::feed(const QByteArray& bytes, qint64 nowMs, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (!bytes.isEmpty()) {
        m_rx.append(bytes);
    }
    if (m_rx.size() > 1024) {
        m_rx.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    SessionError status = SessionOk;
    while (!m_rx.isEmpty()) {
        if (at8(m_rx, 0) != 0x68) {
            m_rx.remove(0, 1);
            continue;
        }
        if (m_rx.size() < 2) {
            status = SessionNeedMore;
            break;
        }
        const int length = at8(m_rx, 1);
        if (length < 4 || length > 253) {
            m_rx.remove(0, 1);
            continue;
        }
        if (m_rx.size() < 2 + length) {
            status = SessionNeedMore;
            break;
        }
        const QByteArray one = m_rx.left(2 + length);
        m_rx.remove(0, 2 + length);
        parseApdu(one, nowMs);
    }
    setLastError(status);
    return status;
}

bool Iec104Session::takeApdu(Iec104Apdu* out)
{
    if (out == 0 || m_apdus.isEmpty()) {
        return false;
    }
    *out = m_apdus.takeFirst();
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
    const QVector<QByteArray> held = m_heldAsdu;
    m_heldAsdu.clear();
    for (int i = 0; i < held.size(); ++i) {
        QByteArray frame;
        if (encodeInformation(held.at(i), nowMs, &frame) != SessionOk) {
            for (int j = i; j < held.size(); ++j) {
                m_heldAsdu.append(held.at(j));
            }
            return;
        }
        queueFrame(frame);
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
    QVector<QByteArray> held;
    if (standbyUp) {
        for (int i = 0; i < m_pendingI.size(); ++i) {
            held.append(m_pendingI.at(i).asdu);
        }
    }
    dualNetPath().markDown(failed);
    if (writes != 0) {
        *writes = dualNetPath().takeWrites();
    }
    m_pendingI.clear();
    m_uWait = false;
    m_uFrame.clear();
    if (!standbyUp) {
        m_heldAsdu.clear();
        return false;
    }
    m_heldAsdu = held;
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

SessionTick Iec104Session::onTick(qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    const TimeoutConfig& timing = timeoutConfig();
    bool exhausted = false;
    if (m_uWait && deadlineReached(nowMs, m_uSentAtMs, timing.ackTimeoutMs)) {
        if (m_uAttempts > timing.retryLimit) {
            exhausted = true;
        } else {
            ++m_uAttempts;
            m_uSentAtMs = nowMs;
            queueFrame(m_uFrame);
            touch(nowMs);
        }
    }
    if (!exhausted && linkState() != LinkStateTimeout && !m_pendingI.isEmpty()
        && deadlineReached(nowMs, m_pendingI.at(0).sentAtMs, timing.ackTimeoutMs)) {
        if (m_pendingI[0].attempts > timing.retryLimit) {
            exhausted = true;
        } else {
            ++m_pendingI[0].attempts;
            m_pendingI[0].sentAtMs = nowMs;
            QByteArray frame;
            if (buildI(m_pendingI[0].ns, m_vr, m_pendingI[0].asdu, &frame) == SessionOk) {
                queueFrame(frame);
                touch(nowMs);
            }
        }
    }
    if (exhausted) {
        if (!failover(nowMs, &tick.yxWrites)) {
            m_uWait = false;
            m_uFrame.clear();
            m_pendingI.clear();
            m_heldAsdu.clear();
            setLinkState(LinkStateTimeout);
            setLastError(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
        }
    }
    if (linkState() == LinkStateUp && !m_uWait) {
        if (m_t2Armed && deadlineReached(nowMs, m_t2StartMs, timing.ackDelayMs)) {
            queueS(nowMs);
        } else if (m_activityKnown && deadlineReached(nowMs, m_lastActivityMs, timing.idleTimeoutMs)) {
            QByteArray frame;
            if (encodeTestFr(nowMs, &frame) == SessionOk) {
                queueFrame(frame);
            }
        }
    }
    drainOutgoing(&tick.sendFrames, &tick.netSides);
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
        if (!failover(nowMs, &tick.yxWrites)) {
            m_uWait = false;
            m_uFrame.clear();
            m_pendingI.clear();
            m_heldAsdu.clear();
            setLinkState(LinkStateTimeout);
            setLastError(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
        }
        drainOutgoing(&tick.sendFrames, &tick.netSides);
        tick.linkState = linkState();
        return tick;
    }
    dualNetPath().markDown(netSide);
    tick.yxWrites = dualNetPath().takeWrites();
    if (!dualNet().hasUpSide()) {
        m_uWait = false;
        m_uFrame.clear();
        m_pendingI.clear();
        m_heldAsdu.clear();
        setLinkState(LinkStateTimeout);
        setLastError(SessionRetryExceeded);
        tick.error = SessionRetryExceeded;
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
