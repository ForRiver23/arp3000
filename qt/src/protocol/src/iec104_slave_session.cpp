#include "arp/protocol/iec104_slave_session.h"

namespace arp {
namespace protocol {

namespace {

// 命令字节：SCO 的 S/E 位和 DCO 的 S/E 位都在 bit7；SCS 在 bit0；DCS 在 bit0 至 bit1，2 为合。
const quint8 kSelectBit = 0x80;
const quint8 kScsOn = 0x01;
const quint8 kDcsMask = 0x03;
const quint8 kDcsOn = 0x02;
// 否定确认在 COT 中是 P/N 位（bit6）。
const quint8 kCotNegative = 0x40;
// 传送原因：激活确认 7，被询问 20，激活终止 10，变化上送 3。
const quint8 kCotActCon = 7;
const quint8 kCotInterrogated = 20;
const quint8 kCotActTerm = 10;
const quint8 kCotSpontaneous = 3;

// U 帧固定 6 字节：启动字符 0x68，长度 0x04，控制域第一字节为 control，其余为 0。
bool isUControl(const QByteArray& frame, quint8 control)
{
    return frame.size() >= 6
        && static_cast<quint8>(frame.at(0)) == 0x68
        && static_cast<quint8>(frame.at(1)) == 0x04
        && static_cast<quint8>(frame.at(2)) == control
        && static_cast<quint8>(frame.at(3)) == 0
        && static_cast<quint8>(frame.at(4)) == 0
        && static_cast<quint8>(frame.at(5)) == 0;
}

}  // namespace

Iec104SlavePoint::Iec104SlavePoint()
    : pointId(0)
    , kind(Iec104PointSingle)
    , on(false)
    , normalized(0)
    , shortFloat(0)
    , counter(0)
    , invalid(false)
{}

Iec104SlaveCommand::Iec104SlaveCommand()
    : typeId(0)
    , pointId(0)
    , infoByte(0)
    , select(false)
    , on(false)
    , integerValue(0)
    , hasInteger(false)
    , realValue(0)
    , hasReal(false)
{}

Iec104SlaveEvent::Iec104SlaveEvent()
    : kind(Iec104EventNone)
    , qoi(0)
    , command()
{}

Iec104SlaveSession::Iec104SlaveSession(const ProtocolName& name, const CommPortLink& port, quint16 commonAddress)
    : m_name(name)
    , m_port(port)
    , m_commonAddress(commonAddress)
    , m_session(0)
    , m_started(false)
    , m_events()
{
    resetSession();
}

Iec104SlaveSession::~Iec104SlaveSession()
{
    delete m_session;
    m_session = 0;
}

void Iec104SlaveSession::resetSession()
{
    delete m_session;
    m_session = new Iec104Session(m_name);
    m_session->setCommPort(m_port);
    m_session->setCommonAddress(m_commonAddress);
}

bool Iec104SlaveSession::started() const
{
    return m_started;
}

SessionError Iec104SlaveSession::feed(const QByteArray& bytes, qint64 nowMs, int netSide, QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    if (isUControl(bytes, Iec104StartDtAct)) {
        // 新一次 STARTDT 从零开始计序号。
        resetSession();
        m_started = true;
        QByteArray confirm;
        const SessionError error = m_session->encodeStartDtCon(nowMs, &confirm);
        if (error != SessionOk) {
            return error;
        }
        out->append(confirm);
        return SessionOk;
    }
    const SessionError fed = m_session->feed(bytes, nowMs, netSide);
    if (fed != SessionOk && fed != SessionNeedMore) {
        appendOutgoing(out);
        return fed;
    }
    Iec104Apdu apdu;
    while (m_session->takeApdu(&apdu)) {
        if (apdu.error != SessionOk) {
            continue;
        }
        if (apdu.format == Iec104FormatU) {
            QByteArray frame;
            SessionError error = SessionOk;
            if (apdu.uControl == Iec104StopDtAct) {
                m_started = false;
                error = m_session->encodeStopDtCon(nowMs, &frame);
            } else if (apdu.uControl == Iec104TestFrAct) {
                error = m_session->encodeTestFrCon(nowMs, &frame);
            }
            if (error != SessionOk) {
                return error;
            }
            if (!frame.isEmpty()) {
                out->append(frame);
            }
            continue;
        }
        if (apdu.format != Iec104FormatI) {
            continue;
        }
        if (apdu.typeId == C_IC_NA_1) {
            Iec104SlaveEvent event;
            event.kind = Iec104EventGi;
            event.qoi = apdu.infoByte;
            m_events.append(event);
            continue;
        }
        if (apdu.typeId == C_SC_NA_1 || apdu.typeId == C_DC_NA_1 || apdu.typeId == C_RC_NA_1
            || apdu.typeId == C_SE_NA_1 || apdu.typeId == C_SE_NB_1 || apdu.typeId == C_SE_NC_1
            || apdu.typeId == C_CI_NA_1 || apdu.typeId == C_CS_NA_1) {
            Iec104SlaveEvent event;
            event.kind = apdu.typeId == C_CS_NA_1 ? Iec104EventTimeSync : Iec104EventCommand;
            event.command.typeId = apdu.typeId;
            event.command.pointId = apdu.pointId;
            event.command.infoByte = apdu.infoByte;
            event.command.absoluteTime = apdu.absoluteTime;
            event.command.integerValue = apdu.integerValue;
            event.command.hasInteger = apdu.hasInteger;
            event.command.realValue = apdu.realValue;
            event.command.hasReal = apdu.hasReal;
            event.command.select = (apdu.infoByte & kSelectBit) != 0;
            if (apdu.typeId == C_SC_NA_1) {
                event.command.on = (apdu.infoByte & kScsOn) != 0;
            } else if (apdu.typeId == C_DC_NA_1) {
                event.command.on = (apdu.infoByte & kDcsMask) == kDcsOn;
            }
            m_events.append(event);
        }
    }
    appendOutgoing(out);
    return fed;
}

bool Iec104SlaveSession::takeEvent(Iec104SlaveEvent* out)
{
    if (out == 0 || m_events.isEmpty()) {
        return false;
    }
    *out = m_events.takeFirst();
    return true;
}

SessionError Iec104SlaveSession::answerGeneralInterrogation(quint8 qoi, const QVector<Iec104SlavePoint>& points,
                                                           qint64 nowMs, QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    QByteArray confirm;
    SessionError error = m_session->encodeGeneralInterrogation(qoi, kCotActCon, nowMs, &confirm);
    if (error != SessionOk) {
        return error;
    }
    out->append(confirm);
    for (int i = 0; i < points.size(); ++i) {
        QByteArray frame;
        error = encodePoint(points.at(i), kCotInterrogated, nowMs, &frame);
        if (error != SessionOk) {
            return error;
        }
        out->append(frame);
    }
    QByteArray end;
    error = m_session->encodeGeneralInterrogation(qoi, kCotActTerm, nowMs, &end);
    if (error != SessionOk) {
        return error;
    }
    out->append(end);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::sendChange(const Iec104SlavePoint& point, qint64 nowMs, QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    QByteArray frame;
    const SessionError error = encodePoint(point, kCotSpontaneous, nowMs, &frame);
    if (error != SessionOk) {
        return error;
    }
    out->append(frame);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::sendSinglePointTime(quint32 pointId, bool on, const QDateTime& time, qint64 nowMs,
                                                     QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    QByteArray frame;
    const SessionError error =
        m_session->encodeSinglePointTime(pointId, makeSiq(on, false), time, kCotSpontaneous, nowMs, &frame);
    if (error != SessionOk) {
        return error;
    }
    out->append(frame);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::confirmCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                                QVector<QByteArray>* out)
{
    return commandReply(command, positive ? kCotActCon : static_cast<quint8>(kCotActCon | kCotNegative), nowMs, out);
}

SessionError Iec104SlaveSession::terminateCommand(const Iec104SlaveCommand& command, bool positive, qint64 nowMs,
                                                  QVector<QByteArray>* out)
{
    return commandReply(command, positive ? kCotActTerm : static_cast<quint8>(kCotActTerm | kCotNegative), nowMs,
                        out);
}

SessionError Iec104SlaveSession::commandReply(const Iec104SlaveCommand& command, quint8 cot, qint64 nowMs,
                                              QVector<QByteArray>* out)
{
    if (out == 0 || m_session == 0) {
        return SessionRejected;
    }
    out->clear();
    QByteArray frame;
    SessionError error = SessionRejected;
    if (command.typeId == C_SC_NA_1) {
        error = m_session->encodeSingleCommand(command.pointId, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_DC_NA_1) {
        error = m_session->encodeDoubleCommand(command.pointId, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_RC_NA_1) {
        error = m_session->encodeRegulatingStep(command.pointId, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_SE_NA_1) {
        error = m_session->encodeNormalizedSetpoint(command.pointId, command.integerValue, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_SE_NB_1) {
        error = m_session->encodeScaledSetpoint(command.pointId, command.integerValue, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_SE_NC_1) {
        error = m_session->encodeShortFloatSetpoint(command.pointId, command.realValue, command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_CI_NA_1) {
        error = m_session->encodeCounterInterrogation(command.infoByte, cot, nowMs, &frame);
    } else if (command.typeId == C_CS_NA_1) {
        error = m_session->encodeTimeSync(command.absoluteTime, cot, nowMs, &frame);
    } else {
        return SessionRejected;
    }
    if (error != SessionOk) {
        return error;
    }
    out->append(frame);
    appendOutgoing(out);
    return SessionOk;
}

SessionError Iec104SlaveSession::encodePoint(const Iec104SlavePoint& point, quint8 cot, qint64 nowMs, QByteArray* out)
{
    switch (point.kind) {
    case Iec104PointSingle:
        return m_session->encodeSinglePoint(point.pointId, makeSiq(point.on, point.invalid), cot, nowMs, out);
    case Iec104PointNormalized:
        return m_session->encodeNormalized(point.pointId, point.normalized, makeQds(false, point.invalid), cot, nowMs,
                                           out);
    case Iec104PointShortFloat:
        return m_session->encodeShortFloat(point.pointId, point.shortFloat, makeQds(false, point.invalid), cot, nowMs,
                                           out);
    case Iec104PointIntegrated:
        return m_session->encodeIntegratedTotal(point.pointId, point.counter, point.invalid ? 0x80 : 0, cot, nowMs, out);
    }
    return SessionRejected;
}

void Iec104SlaveSession::appendOutgoing(QVector<QByteArray>* out)
{
    const QVector<QByteArray> queued = m_session->pullOutgoing();
    for (int i = 0; i < queued.size(); ++i) {
        out->append(queued.at(i));
    }
}

}  // namespace protocol
}  // namespace arp
