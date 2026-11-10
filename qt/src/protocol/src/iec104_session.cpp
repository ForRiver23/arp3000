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
        return 5;
    case M_SP_TB_1:
        return 8;
    case C_CS_NA_1:
        return 7;
    default:
        return -1;
    }
}

SessionError writeHeader(QByteArray* asdu, quint16 commonAddress, bool commonSet, quint8 typeId, quint8 cot, quint32 pointId, bool checkPoint)
{
    if (!commonSet) {
        return SessionNotConfigured;
    }
    if (cot > 63) {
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
        apdu->role = RoleCommand;
        apdu->infoByte = at8(asdu, base);
        apdu->hasInfoByte = true;
        break;
    case C_IC_NA_1:
        apdu->role = RoleNone;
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
    , hasTime(false)
    , absoluteTime()
    , asdu()
{
}

Iec104Session::Iec104Session(const ProtocolName& name)
    : Session(name)
    , commonAddress_(0)
    , commonSet_(false)
    , k_(12)
    , w_(8)
    , vs_(0)
    , vr_(0)
    , recvSinceAck_(0)
    , t2Armed_(false)
    , t2StartMs_(0)
    , activityKnown_(false)
    , lastActivityMs_(0)
    , uWait_(false)
    , uControl_(0)
    , uFrame_()
    , uSentAtMs_(0)
    , uAttempts_(0)
    , pendingI_()
    , apdus_()
    , outgoing_()
    , rx_()
{
}

void Iec104Session::setCommonAddress(quint16 address)
{
    commonAddress_ = address;
    commonSet_ = true;
}

quint16 Iec104Session::commonAddress() const
{
    return commonAddress_;
}

SessionError Iec104Session::setWindow(int k, int w)
{
    if (k < 1 || w < 1 || k > 32767 || w > 32767) {
        return SessionRejected;
    }
    k_ = k;
    w_ = w;
    return SessionOk;
}

int Iec104Session::sendWindow() const
{
    return k_;
}

int Iec104Session::recvWindow() const
{
    return w_;
}

int Iec104Session::sendSequence() const
{
    return vs_;
}

int Iec104Session::receiveSequence() const
{
    return vr_;
}

SessionError Iec104Session::checkPoint(quint32 pointId) const
{
    if (!commonSet_) {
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
    activityKnown_ = true;
    lastActivityMs_ = nowMs;
}

void Iec104Session::queueS(qint64 nowMs)
{
    QByteArray frame;
    if (buildS(vr_, &frame) != SessionOk) {
        return;
    }
    queueFrame(frame);
    t2Armed_ = false;
    recvSinceAck_ = 0;
    touch(nowMs);
}

void Iec104Session::ackThrough(int recvSeq)
{
    QVector<PendingI> keep;
    for (int i = 0; i < pendingI_.size(); ++i) {
        const int delta = (recvSeq - pendingI_.at(i).ns) & 0x7FFF;
        if (delta > 0 && delta < 0x4000) {
            continue;
        }
        keep.append(pendingI_.at(i));
    }
    pendingI_ = keep;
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
        if (uWait_) {
            setLastError(SessionBusy);
            return SessionBusy;
        }
        if (control != Iec104StartDtAct && linkState() != LinkStateUp) {
            setLastError(SessionRejected);
            return SessionRejected;
        }
        *out = frame;
        uWait_ = true;
        uControl_ = control;
        uFrame_ = frame;
        uSentAtMs_ = nowMs;
        uAttempts_ = 1;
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
    if (!transportReady() || !commonSet_) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (linkState() != LinkStateUp) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (pendingI_.size() >= k_) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    QByteArray frame;
    const SessionError built = buildI(vs_, vr_, asdu, &frame);
    if (built != SessionOk) {
        setLastError(built);
        return built;
    }
    *out = frame;
    PendingI item;
    item.ns = vs_;
    item.asdu = asdu;
    item.sentAtMs = nowMs;
    item.attempts = 1;
    pendingI_.append(item);
    vs_ = (vs_ + 1) & 0x7FFF;
    recvSinceAck_ = 0;
    t2Armed_ = false;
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_SP_NA_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_DP_NA_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_ME_NA_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_ME_NB_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_ME_NC_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, M_SP_TB_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, C_SC_NA_1, cot, pointId, true);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, C_DC_NA_1, cot, pointId, true);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, dco);
    return encodeInformation(asdu, nowMs, out);
}

SessionError Iec104Session::encodeGeneralInterrogation(quint8 qoi, quint8 cot, qint64 nowMs, QByteArray* out)
{
    QByteArray asdu;
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, C_IC_NA_1, cot, 0, false);
    if (header != SessionOk) {
        setLastError(header);
        return header;
    }
    appendByte(&asdu, qoi);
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
    const SessionError header = writeHeader(&asdu, commonAddress_, commonSet_, C_CS_NA_1, cot, 0, false);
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
                const bool sequenceOk = linkState() == LinkStateUp && apdu.sendSeq == vr_;
                if (apdu.error == SessionOk && !sequenceOk) {
                    apdu.error = SessionUnexpected;
                }
                if (apdu.error == SessionOk) {
                    vr_ = (vr_ + 1) & 0x7FFF;
                    ackThrough(apdu.recvSeq);
                    ++recvSinceAck_;
                    if (!t2Armed_) {
                        t2Armed_ = true;
                        t2StartMs_ = nowMs;
                    }
                    if (recvSinceAck_ >= w_) {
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
                    if (uWait_ && uControl_ == Iec104StartDtAct) {
                        uWait_ = false;
                        uFrame_.clear();
                    }
                    setLinkState(LinkStateUp);
                    flushHeld(nowMs);
                } else if (c0 == Iec104StopDtCon) {
                    if (uWait_ && uControl_ == Iec104StopDtAct) {
                        uWait_ = false;
                        uFrame_.clear();
                    }
                    setLinkState(LinkStateStopped);
                } else if (c0 == Iec104TestFrCon) {
                    if (uWait_ && uControl_ == Iec104TestFrAct) {
                        uWait_ = false;
                        uFrame_.clear();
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
    if (apdus_.size() >= 32) {
        apdus_.remove(0);
    }
    apdus_.append(apdu);
}

SessionError Iec104Session::feed(const QByteArray& bytes, qint64 nowMs, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (!bytes.isEmpty()) {
        rx_.append(bytes);
    }
    if (rx_.size() > 1024) {
        rx_.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    SessionError status = SessionOk;
    while (!rx_.isEmpty()) {
        if (at8(rx_, 0) != 0x68) {
            rx_.remove(0, 1);
            continue;
        }
        if (rx_.size() < 2) {
            status = SessionNeedMore;
            break;
        }
        const int length = at8(rx_, 1);
        if (length < 4 || length > 253) {
            rx_.remove(0, 1);
            continue;
        }
        if (rx_.size() < 2 + length) {
            status = SessionNeedMore;
            break;
        }
        const QByteArray one = rx_.left(2 + length);
        rx_.remove(0, 2 + length);
        parseApdu(one, nowMs);
    }
    setLastError(status);
    return status;
}

bool Iec104Session::takeApdu(Iec104Apdu* out)
{
    if (out == 0 || apdus_.isEmpty()) {
        return false;
    }
    *out = apdus_.takeFirst();
    return true;
}

void Iec104Session::queueFrame(const QByteArray& frame)
{
    const QVector<int> sides = dualNet().transmitSides();
    if (sides.isEmpty()) {
        outgoing_.append(frame);
        outgoingSides_.append(NetSideNone);
        return;
    }
    for (int i = 0; i < sides.size(); ++i) {
        outgoing_.append(frame);
        outgoingSides_.append(sides.at(i));
    }
}

void Iec104Session::drainOutgoing(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != 0) {
        *frames = outgoing_;
    }
    if (sides != 0) {
        *sides = outgoingSides_;
    }
    outgoing_.clear();
    outgoingSides_.clear();
}

void Iec104Session::flushHeld(qint64 nowMs)
{
    const QVector<QByteArray> held = heldAsdu_;
    heldAsdu_.clear();
    for (int i = 0; i < held.size(); ++i) {
        QByteArray frame;
        if (encodeInformation(held.at(i), nowMs, &frame) != SessionOk) {
            for (int j = i; j < held.size(); ++j) {
                heldAsdu_.append(held.at(j));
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
        for (int i = 0; i < pendingI_.size(); ++i) {
            held.append(pendingI_.at(i).asdu);
        }
    }
    dualNetPath().markDown(failed);
    if (writes != 0) {
        *writes = dualNetPath().takeWrites();
    }
    pendingI_.clear();
    uWait_ = false;
    uFrame_.clear();
    if (!standbyUp) {
        heldAsdu_.clear();
        return false;
    }
    heldAsdu_ = held;
    vs_ = 0;
    vr_ = 0;
    recvSinceAck_ = 0;
    t2Armed_ = false;
    QByteArray start;
    if (buildU(Iec104StartDtAct, &start) != SessionOk) {
        return false;
    }
    uWait_ = true;
    uControl_ = Iec104StartDtAct;
    uFrame_ = start;
    uSentAtMs_ = nowMs;
    uAttempts_ = 1;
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
    return uWait_ || !pendingI_.isEmpty();
}

SessionTick Iec104Session::onTick(qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    const TimeoutConfig& timing = timeoutConfig();
    bool exhausted = false;
    if (uWait_ && deadlineReached(nowMs, uSentAtMs_, timing.ackTimeoutMs)) {
        if (uAttempts_ > timing.retryLimit) {
            exhausted = true;
        } else {
            ++uAttempts_;
            uSentAtMs_ = nowMs;
            queueFrame(uFrame_);
            touch(nowMs);
        }
    }
    if (!exhausted && linkState() != LinkStateTimeout && !pendingI_.isEmpty()
        && deadlineReached(nowMs, pendingI_.at(0).sentAtMs, timing.ackTimeoutMs)) {
        if (pendingI_[0].attempts > timing.retryLimit) {
            exhausted = true;
        } else {
            ++pendingI_[0].attempts;
            pendingI_[0].sentAtMs = nowMs;
            QByteArray frame;
            if (buildI(pendingI_[0].ns, vr_, pendingI_[0].asdu, &frame) == SessionOk) {
                queueFrame(frame);
                touch(nowMs);
            }
        }
    }
    if (exhausted) {
        if (!failover(nowMs, &tick.yxWrites)) {
            uWait_ = false;
            uFrame_.clear();
            pendingI_.clear();
            heldAsdu_.clear();
            setLinkState(LinkStateTimeout);
            setLastError(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
        }
    }
    if (linkState() == LinkStateUp && !uWait_) {
        if (t2Armed_ && deadlineReached(nowMs, t2StartMs_, timing.ackDelayMs)) {
            queueS(nowMs);
        } else if (activityKnown_ && deadlineReached(nowMs, lastActivityMs_, timing.idleTimeoutMs)) {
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
            uWait_ = false;
            uFrame_.clear();
            pendingI_.clear();
            heldAsdu_.clear();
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
        uWait_ = false;
        uFrame_.clear();
        pendingI_.clear();
        heldAsdu_.clear();
        setLinkState(LinkStateTimeout);
        setLastError(SessionRetryExceeded);
        tick.error = SessionRetryExceeded;
        tick.linkState = linkState();
        return tick;
    }
    if (uWait_) {
        queueFrame(uFrame_);
        uSentAtMs_ = nowMs;
    } else if (!pendingI_.isEmpty()) {
        QByteArray frame;
        if (buildI(pendingI_[0].ns, vr_, pendingI_[0].asdu, &frame) == SessionOk) {
            queueFrame(frame);
            pendingI_[0].sentAtMs = nowMs;
        }
    }
    drainOutgoing(&tick.sendFrames, &tick.netSides);
    tick.linkState = linkState();
    return tick;
}

}  // namespace protocol
}  // namespace arp
