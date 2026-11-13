#include "arp/protocol/iec103_session.h"

#include "byte_util.h"

namespace arp {
namespace protocol {

namespace {

quint16 packMeasurandChecked(int value, bool errorBit, bool* overflow)
{
    bool ov = false;
    if (value > 4095) {
        value = 4095;
        ov = true;
    } else if (value < -4096) {
        value = -4096;
        ov = true;
    }
    quint16 measurand = static_cast<quint16>(value & 0x1FFF);
    if (errorBit) {
        measurand = static_cast<quint16>(measurand | 0x4000);
    }
    if (ov) {
        measurand = static_cast<quint16>(measurand | 0x8000);
    }
    if (overflow != 0) {
        *overflow = ov;
    }
    return measurand;
}

int unpackMeasurand(quint16 raw, bool* overflow, bool* errorBit)
{
    if (overflow != 0) {
        *overflow = (raw & 0x8000) != 0;
    }
    if (errorBit != 0) {
        *errorBit = (raw & 0x4000) != 0;
    }
    int value = raw & 0x1FFF;
    if ((value & 0x1000) != 0) {
        value -= 0x2000;
    }
    return value;
}

}  // namespace

Iec103Frame::Iec103Frame()
    : error(SessionOk)
    , kind(Iec103FrameNone)
    , control(0)
    , linkAddress(0)
    , prm(false)
    , fcbOrAcd(false)
    , fcvOrDfc(false)
    , functionCode(0)
    , asdu()
    , typeId(0)
    , vsq(0)
    , cot(0)
    , commonAddress(0)
    , fun(0)
    , inf(0)
    , role(RoleNone)
    , dpi(-1)
    , scn(-1)
    , measurand(0)
    , measurandValid(false)
    , measurandOverflow(false)
    , measurandError(false)
    , relativeTime(0)
    , faultNumber(0)
    , sinOrRii(0)
    , hasCp32(false)
    , hasCp56(false)
    , hour(0)
    , minute(0)
    , millisecond(0)
    , timeInvalid(false)
    , absoluteTime()
{
}

Iec103Session::Iec103Session(const ProtocolName& name)
    : Session(name)
    , m_linkAddress(0)
    , m_commonAddress(0)
    , m_linkAddressSet(false)
    , m_commonAddressSet(false)
    , m_fcb(false)
    , m_frames()
    , m_rx()
{
}

void Iec103Session::setLinkAddress(quint8 address)
{
    m_linkAddress = address;
    m_linkAddressSet = true;
}

void Iec103Session::setCommonAddress(quint8 address)
{
    m_commonAddress = address;
    m_commonAddressSet = true;
}

quint8 Iec103Session::linkAddress() const
{
    return m_linkAddress;
}

quint8 Iec103Session::commonAddress() const
{
    return m_commonAddress;
}

SessionError Iec103Session::buildFixedFrame(quint8 linkAddress, quint8 control, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    QByteArray frame;
    appendByte(&frame, 0x10);
    appendByte(&frame, control);
    appendByte(&frame, linkAddress);
    appendByte(&frame, static_cast<quint8>(control + linkAddress));
    appendByte(&frame, 0x16);
    *out = frame;
    return SessionOk;
}

SessionError Iec103Session::buildVariableFrame(quint8 linkAddress, quint8 control, const QByteArray& asdu, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (asdu.size() > 253) {
        return SessionBadLength;
    }
    const int length = 2 + asdu.size();
    QByteArray frame;
    appendByte(&frame, 0x68);
    appendByte(&frame, static_cast<quint8>(length));
    appendByte(&frame, static_cast<quint8>(length));
    appendByte(&frame, 0x68);
    appendByte(&frame, control);
    appendByte(&frame, linkAddress);
    frame.append(asdu);
    unsigned sum = static_cast<unsigned>(control) + linkAddress;
    for (int i = 0; i < asdu.size(); ++i) {
        sum += at8(asdu, i);
    }
    appendByte(&frame, static_cast<quint8>(sum & 0xFF));
    appendByte(&frame, 0x16);
    *out = frame;
    return SessionOk;
}

SessionError Iec103Session::requireLink() const
{
    if (!portIsOpen() || !m_linkAddressSet) {
        return SessionNotConfigured;
    }
    if (serialReady()) {
        return SessionOk;
    }
    if (dualNet().enabled() && dualNet().hasUpSide()) {
        return SessionOk;
    }
    return SessionNotConfigured;
}

SessionError Iec103Session::requireAsdu() const
{
    if (requireLink() != SessionOk || !m_commonAddressSet) {
        return SessionNotConfigured;
    }
    return SessionOk;
}

bool knownPrimaryFc(quint8 functionCode)
{
    switch (functionCode) {
    case Iec103FcReset:
    case Iec103FcResetUser:
    case Iec103FcUserData:
    case Iec103FcUserDataNoReply:
    case Iec103FcRequestLinkStatus:
    case Iec103FcClass1:
    case Iec103FcClass2:
        return true;
    default:
        return false;
    }
}

bool knownSecondaryFc(quint8 functionCode)
{
    switch (functionCode) {
    case Iec103SecAck:
    case Iec103SecNack:
    case Iec103SecUserData:
    case Iec103SecNoData:
    case Iec103SecLinkStatus:
        return true;
    default:
        return false;
    }
}

SessionError Iec103Session::sendPrimary(quint8 functionCode, bool fcv, const QByteArray& asdu, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!knownPrimaryFc(functionCode)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const SessionError ready = asdu.isEmpty() ? requireLink() : requireAsdu();
    if (ready != SessionOk) {
        setLastError(ready);
        return ready;
    }
    if (hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    quint8 control = static_cast<quint8>(0x40 | (functionCode & 0x0F));
    if (fcv) {
        control = static_cast<quint8>(control | 0x10);
        if (m_fcb) {
            control = static_cast<quint8>(control | 0x20);
        }
    }
    QByteArray frame;
    const SessionError error = asdu.isEmpty()
        ? buildFixedFrame(m_linkAddress, control, &frame)
        : buildVariableFrame(m_linkAddress, control, asdu, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    *out = frame;
    if (m_linkAddress != 0) {
        armRetransmit(frame, nowMs);
    }
    if (linkState() != LinkStateUp) {
        setLinkState(LinkStateOpening);
    }
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec103Session::sendSecondary(quint8 control, const QByteArray& asdu, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    const SessionError ready = asdu.isEmpty() ? requireLink() : requireAsdu();
    if (ready != SessionOk) {
        setLastError(ready);
        return ready;
    }
    QByteArray frame;
    const SessionError error = asdu.isEmpty()
        ? buildFixedFrame(m_linkAddress, control, &frame)
        : buildVariableFrame(m_linkAddress, control, asdu, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    *out = frame;
    setLastError(SessionOk);
    return SessionOk;
}

SessionError Iec103Session::encodeRequestLinkStatus(qint64 nowMs, QByteArray* out)
{
    return sendPrimary(Iec103FcRequestLinkStatus, false, QByteArray(), nowMs, out);
}

SessionError Iec103Session::encodeResetLink(qint64 nowMs, QByteArray* out)
{
    m_fcb = false;
    return sendPrimary(Iec103FcReset, false, QByteArray(), nowMs, out);
}

SessionError Iec103Session::encodeClassPoll(int dataClass, qint64 nowMs, QByteArray* out)
{
    if (dataClass != 1 && dataClass != 2) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint8 functionCode = dataClass == 1 ? static_cast<quint8>(Iec103FcClass1) : static_cast<quint8>(Iec103FcClass2);
    return sendPrimary(functionCode, true, QByteArray(), nowMs, out);
}

SessionError Iec103Session::encodeGeneralInterrogation(quint8 scn, qint64 nowMs, QByteArray* out)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GeneralInterrogation));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 9);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    appendByte(&asdu, scn);
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeTimeSync(const QDateTime& time, qint64 nowMs, QByteArray* out)
{
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    quint8 cp56[7];
    const SessionError timeError = encodeCp56(time, cp56);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeSync));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 8);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    for (int i = 0; i < 7; ++i) {
        appendByte(&asdu, cp56[i]);
    }
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeGeneralCommand(int fun, int inf, quint8 dco, quint8 rii, qint64 nowMs, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (requireAsdu() != SessionOk) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103GeneralCommand));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, 20);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dco);
    appendByte(&asdu, rii);
    return sendPrimary(Iec103FcUserData, true, asdu, nowMs, out);
}

SessionError Iec103Session::encodeSecondaryFixed(quint8 functionCode, bool acd, bool dfc, QByteArray* out)
{
    if (!knownSecondaryFc(functionCode)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 control = static_cast<quint8>(functionCode & 0x0F);
    if (acd) {
        control = static_cast<quint8>(control | 0x20);
    }
    if (dfc) {
        control = static_cast<quint8>(control | 0x10);
    }
    return sendSecondary(control, QByteArray(), out);
}

SessionError Iec103Session::encodeDigitalStatus(int fun, int inf, quint8 dpi, const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeTagged));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dpi);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    appendByte(&asdu, sin);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeProtectionEvent(int fun, int inf, quint8 dpi, quint16 relativeTime, quint16 faultNumber,
                                                   const QDateTime& time, quint8 sin, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103TimeTaggedRelative));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendByte(&asdu, dpi);
    appendU16le(&asdu, relativeTime);
    appendU16le(&asdu, faultNumber);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    appendByte(&asdu, sin);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeAnalog(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint16 mea = packMeasurandChecked(measurand, errorBit, 0);
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103Measurand));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendU16le(&asdu, mea);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeMeasurandI(int fun, int inf, int measurand, bool errorBit, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    const quint16 mea = packMeasurandChecked(measurand, errorBit, 0);
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103MeasurandI));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendU16le(&asdu, mea);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeMeasurandRelative(int fun, int inf, int measurand, quint16 relativeTime, quint16 faultNumber,
                                                   const QDateTime& time, quint8 cot, QByteArray* out)
{
    if (!fitsOctet(fun) || !fitsOctet(inf)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    quint8 cp32[4];
    const SessionError timeError = encodeCp32(time, cp32);
    if (timeError != SessionOk) {
        setLastError(timeError);
        return timeError;
    }
    const quint16 mea = packMeasurandChecked(measurand, false, 0);
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103MeasurandRelative));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, static_cast<quint8>(fun));
    appendByte(&asdu, static_cast<quint8>(inf));
    appendU16le(&asdu, mea);
    appendU16le(&asdu, relativeTime);
    appendU16le(&asdu, faultNumber);
    for (int i = 0; i < 4; ++i) {
        appendByte(&asdu, cp32[i]);
    }
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

SessionError Iec103Session::encodeInterrogationEnd(quint8 scn, quint8 cot, QByteArray* out)
{
    QByteArray asdu;
    appendByte(&asdu, static_cast<quint8>(Iec103InterrogationEnd));
    appendByte(&asdu, 0x81);
    appendByte(&asdu, cot);
    appendByte(&asdu, m_commonAddress);
    appendByte(&asdu, 255);
    appendByte(&asdu, 0);
    appendByte(&asdu, scn);
    return sendSecondary(static_cast<quint8>(Iec103SecUserData), asdu, out);
}

void Iec103Session::fillControl(Iec103Frame* frame)
{
    frame->prm = (frame->control & 0x40) != 0;
    frame->fcbOrAcd = (frame->control & 0x20) != 0;
    frame->fcvOrDfc = (frame->control & 0x10) != 0;
    frame->functionCode = static_cast<quint8>(frame->control & 0x0F);
}

void Iec103Session::decodeAsdu(Iec103Frame* frame) const
{
    const QByteArray& asdu = frame->asdu;
    if (asdu.size() < 6) {
        frame->error = SessionBadLength;
        return;
    }
    frame->typeId = at8(asdu, 0);
    frame->vsq = at8(asdu, 1);
    frame->cot = at8(asdu, 2);
    frame->commonAddress = at8(asdu, 3);
    frame->fun = at8(asdu, 4);
    frame->inf = at8(asdu, 5);
    if (frame->typeId == Iec103TimeTagged) {
        if (asdu.size() < 12) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleDigital;
        frame->dpi = at8(asdu, 6);
        const quint8 cp32[4] = {at8(asdu, 7), at8(asdu, 8), at8(asdu, 9), at8(asdu, 10)};
        frame->sinOrRii = at8(asdu, 11);
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->error = timeError;
            return;
        }
        frame->hasCp32 = true;
    } else if (frame->typeId == Iec103TimeTaggedRelative) {
        if (asdu.size() < 16) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleProtection;
        frame->dpi = at8(asdu, 6);
        const quint8 ret[2] = {at8(asdu, 7), at8(asdu, 8)};
        const quint8 fan[2] = {at8(asdu, 9), at8(asdu, 10)};
        frame->relativeTime = readU16le(ret);
        frame->faultNumber = readU16le(fan);
        const quint8 cp32[4] = {at8(asdu, 11), at8(asdu, 12), at8(asdu, 13), at8(asdu, 14)};
        frame->sinOrRii = at8(asdu, 15);
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->error = timeError;
            return;
        }
        frame->hasCp32 = true;
    } else if (frame->typeId == Iec103MeasurandI || frame->typeId == Iec103Measurand) {
        if (asdu.size() < 8) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleAnalog;
        const quint8 rawBytes[2] = {at8(asdu, 6), at8(asdu, 7)};
        frame->measurand = unpackMeasurand(readU16le(rawBytes), &frame->measurandOverflow, &frame->measurandError);
        frame->measurandValid = true;
    } else if (frame->typeId == Iec103MeasurandRelative) {
        if (asdu.size() < 16) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleAnalog;
        const quint8 rawBytes[2] = {at8(asdu, 6), at8(asdu, 7)};
        frame->measurand = unpackMeasurand(readU16le(rawBytes), &frame->measurandOverflow, &frame->measurandError);
        frame->measurandValid = true;
        const quint8 ret[2] = {at8(asdu, 8), at8(asdu, 9)};
        const quint8 fan[2] = {at8(asdu, 10), at8(asdu, 11)};
        frame->relativeTime = readU16le(ret);
        frame->faultNumber = readU16le(fan);
        const quint8 cp32[4] = {at8(asdu, 12), at8(asdu, 13), at8(asdu, 14), at8(asdu, 15)};
        const SessionError timeError = decodeCp32(cp32, &frame->millisecond, &frame->minute, &frame->hour, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->error = timeError;
            return;
        }
        frame->hasCp32 = true;
    } else if (frame->typeId == Iec103GeneralCommand) {
        if (asdu.size() < 8) {
            frame->error = SessionBadLength;
            return;
        }
        frame->role = RoleCommand;
        frame->dpi = at8(asdu, 6);
        frame->sinOrRii = at8(asdu, 7);
    } else if (frame->typeId == Iec103TimeSync) {
        if (asdu.size() < 13) {
            frame->error = SessionBadLength;
            return;
        }
        quint8 cp56[7];
        for (int i = 0; i < 7; ++i) {
            cp56[i] = at8(asdu, 6 + i);
        }
        const SessionError timeError = decodeCp56(cp56, &frame->absoluteTime, &frame->timeInvalid);
        if (timeError != SessionOk) {
            frame->error = timeError;
            return;
        }
        frame->hasCp56 = true;
        frame->hour = frame->absoluteTime.time().hour();
        frame->minute = frame->absoluteTime.time().minute();
        frame->millisecond = frame->absoluteTime.time().second() * 1000 + frame->absoluteTime.time().msec();
    } else if (frame->typeId == Iec103GeneralInterrogation || frame->typeId == Iec103InterrogationEnd) {
        if (asdu.size() < 7) {
            frame->error = SessionBadLength;
            return;
        }
        frame->scn = at8(asdu, 6);
    }
}

void Iec103Session::noteResponse(const Iec103Frame& frame)
{
    if (!hasOutstanding()) {
        return;
    }
    if (frame.kind != Iec103FrameSingle && frame.prm) {
        return;
    }
    const QByteArray request = outstandingFrame();
    bool fcv = false;
    if (request.size() >= 5 && at8(request, 0) == 0x10) {
        fcv = (at8(request, 1) & 0x10) != 0;
    } else if (request.size() >= 6 && at8(request, 0) == 0x68) {
        fcv = (at8(request, 4) & 0x10) != 0;
    }
    clearRetransmit();
    if (fcv) {
        m_fcb = !m_fcb;
    }
    if (linkState() != LinkStateStopped) {
        setLinkState(LinkStateUp);
    }
}

SessionError Iec103Session::feed(const QByteArray& bytes, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (!bytes.isEmpty()) {
        m_rx.append(bytes);
    }
    if (m_rx.size() > 512) {
        m_rx.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    SessionError status = SessionOk;
    while (!m_rx.isEmpty()) {
        const quint8 first = at8(m_rx, 0);
        if (first == 0xE5) {
            Iec103Frame frame;
            frame.kind = Iec103FrameSingle;
            if (m_frames.size() >= 32) {
                m_frames.remove(0);
            }
            m_frames.append(frame);
            noteResponse(frame);
            m_rx.remove(0, 1);
            continue;
        }
        if (first == 0x10) {
            if (m_rx.size() < 5) {
                status = SessionNeedMore;
                break;
            }
            if (at8(m_rx, 4) != 0x16) {
                m_rx.remove(0, 1);
                continue;
            }
            Iec103Frame frame;
            frame.kind = Iec103FrameFixed;
            frame.control = at8(m_rx, 1);
            frame.linkAddress = at8(m_rx, 2);
            fillControl(&frame);
            const quint8 sum = static_cast<quint8>(frame.control + frame.linkAddress);
            if (sum != at8(m_rx, 3)) {
                frame.error = SessionBadChecksum;
            } else if (m_linkAddressSet && frame.linkAddress != m_linkAddress) {
                frame.error = SessionUnexpected;
            }
            if (m_frames.size() >= 32) {
                m_frames.remove(0);
            }
            m_frames.append(frame);
            if (frame.error == SessionOk) {
                noteResponse(frame);
            }
            m_rx.remove(0, 5);
            continue;
        }
        if (first == 0x68) {
            if (m_rx.size() < 4) {
                status = SessionNeedMore;
                break;
            }
            const quint8 length = at8(m_rx, 1);
            if (length != at8(m_rx, 2) || at8(m_rx, 3) != 0x68 || length < 2) {
                m_rx.remove(0, 1);
                continue;
            }
            const int total = 6 + static_cast<int>(length);
            if (m_rx.size() < total) {
                status = SessionNeedMore;
                break;
            }
            if (at8(m_rx, total - 1) != 0x16) {
                m_rx.remove(0, 1);
                continue;
            }
            Iec103Frame frame;
            frame.kind = Iec103FrameVariable;
            frame.control = at8(m_rx, 4);
            frame.linkAddress = at8(m_rx, 5);
            fillControl(&frame);
            frame.asdu = m_rx.mid(6, length - 2);
            unsigned sum = static_cast<unsigned>(frame.control) + frame.linkAddress;
            for (int i = 0; i < frame.asdu.size(); ++i) {
                sum += at8(frame.asdu, i);
            }
            const bool checksumOk = static_cast<quint8>(sum & 0xFF) == at8(m_rx, total - 2);
            if (!checksumOk) {
                frame.error = SessionBadChecksum;
            } else if (m_linkAddressSet && frame.linkAddress != m_linkAddress) {
                frame.error = SessionUnexpected;
            } else {
                decodeAsdu(&frame);
            }
            if (m_frames.size() >= 32) {
                m_frames.remove(0);
            }
            const bool linkOk = checksumOk && frame.error != SessionUnexpected;
            m_frames.append(frame);
            if (linkOk && frame.error != SessionBadChecksum) {
                noteResponse(m_frames.last());
            }
            m_rx.remove(0, total);
            continue;
        }
        m_rx.remove(0, 1);
    }
    setLastError(status);
    return status;
}

bool Iec103Session::takeFrame(Iec103Frame* out)
{
    if (out == 0 || m_frames.isEmpty()) {
        return false;
    }
    *out = m_frames.takeFirst();
    return true;
}

SessionTick Iec103Session::onTick(qint64 nowMs)
{
    return tickRetransmit(nowMs);
}

}  // namespace protocol
}  // namespace arp
