#include "arp/protocol/modbus_rtu_session.h"

#include "byte_util.h"
#include "modbus_codec.h"

namespace arp {
namespace protocol {

namespace {

ModbusPoint makePoint(PointRole role, int channel, int channelType, qint64 signalId)
{
    ModbusPoint point;
    point.role = role;
    point.channel = channel;
    point.channelType = channelType;
    point.signalId = signalId;
    return point;
}

}  // namespace

ModbusRtuSession::ModbusRtuSession(const ProtocolName& name)
    : Session(name)
    , m_pending()
    , m_rx()
    , m_messages()
{
}

ModbusPoint ModbusRtuSession::digitalPoint(int seqInNode, qint64 yxSignalId)
{
    return makePoint(RoleDigital, seqInNode, 0, yxSignalId);
}

ModbusPoint ModbusRtuSession::analogPoint(int seqInNode, qint64 ycSignalId)
{
    return makePoint(RoleAnalog, seqInNode, 0, ycSignalId);
}

ModbusPoint ModbusRtuSession::powerPoint(int seqInNode, qint64 ymSignalId)
{
    return makePoint(RolePower, seqInNode, 0, ymSignalId);
}

ModbusPoint ModbusRtuSession::controlPoint(int seqInNode, int channelType, qint64 ctrlSignalId)
{
    return makePoint(RoleCommand, seqInNode, channelType, ctrlSignalId);
}

ModbusPoint ModbusRtuSession::setpointPoint(int seqInNode, int channelType, qint64 ysSignalId)
{
    return makePoint(RoleSetpoint, seqInNode, channelType, ysSignalId);
}

SessionError ModbusRtuSession::bindRead(const ModbusPoint& point, ModbusFunction function, quint8 slave, quint16 quantity, ModbusRequest* request)
{
    return modbusBindRead(point, function, slave, quantity, request);
}

SessionError ModbusRtuSession::bindWriteCoils(const ModbusPoint& point, ModbusFunction function, quint8 slave, const QVector<quint8>& coils, ModbusRequest* request)
{
    return modbusBindWriteCoils(point, function, slave, coils, request);
}

SessionError ModbusRtuSession::bindWriteRegisters(const ModbusPoint& point, ModbusFunction function, quint8 slave, const QVector<quint16>& registers, ModbusRequest* request)
{
    return modbusBindWriteRegisters(point, function, slave, registers, request);
}

SessionError ModbusRtuSession::encodeRequest(const ModbusRequest& request, QByteArray* out)
{
    return modbusEncodeRtuRequest(request, out);
}

SessionError ModbusRtuSession::encodeResponse(const ModbusMessage& message, QByteArray* out)
{
    return modbusEncodeRtuResponse(message, out);
}

SessionError ModbusRtuSession::decodeFrame(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out)
{
    return modbusDecodeRtu(frame, asResponse, expectQuantity, out);
}

void ModbusRtuSession::stamp(ModbusMessage* message) const
{
    message->role = m_pending.role;
    message->signalId = m_pending.signalId;
    message->channelType = m_pending.channelType;
    if (message->exception || !message->hasAddress) {
        message->channel = m_pending.channel;
    }
    if (message->exception) {
        message->quantity = m_pending.quantity;
    }
}

SessionError ModbusRtuSession::sendRequest(const ModbusRequest& request, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!serialReady()) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    QByteArray frame;
    const SessionError error = encodeRequest(request, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    *out = frame;
    if (request.slaveAddress != 0) {
        armRetransmit(frame, nowMs);
        m_pending.active = true;
        m_pending.slave = request.slaveAddress;
        m_pending.function = request.function;
        m_pending.channel = request.channel;
        m_pending.quantity = request.quantity;
        m_pending.role = request.role;
        m_pending.signalId = request.signalId;
        m_pending.channelType = request.channelType;
        if (linkState() != LinkStateUp) {
            setLinkState(LinkStateOpening);
        }
    }
    setLastError(SessionOk);
    return SessionOk;
}

SessionError ModbusRtuSession::feed(const QByteArray& bytes)
{
    if (!bytes.isEmpty()) {
        m_rx.append(bytes);
    }
    if (m_rx.size() > 512) {
        m_rx.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    if (!m_pending.active) {
        m_rx.clear();
        return SessionOk;
    }
    while (!m_rx.isEmpty()) {
        if (m_rx.size() < 2) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        if (at8(m_rx, 0) != m_pending.slave) {
            m_rx.remove(0, 1);
            continue;
        }
        const quint8 functionByte = at8(m_rx, 1);
        const quint8 base = static_cast<quint8>(functionByte & 0x7F);
        int need = -1;
        if ((functionByte & 0x80) != 0 && base == static_cast<quint8>(m_pending.function)) {
            need = 5;
        } else if (functionByte == static_cast<quint8>(m_pending.function)) {
            if (functionByte <= ModbusReadInputRegisters) {
                if (m_rx.size() < 3) {
                    setLastError(SessionNeedMore);
                    return SessionNeedMore;
                }
                need = 5 + at8(m_rx, 2);
            } else {
                need = 8;
            }
        }
        if (need < 5 || need > 256) {
            m_rx.remove(0, 1);
            continue;
        }
        if (m_rx.size() < need) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        const QByteArray one = m_rx.left(need);
        ModbusMessage message;
        const SessionError error = decodeFrame(one, true, m_pending.quantity, &message);
        if (error == SessionBadChecksum) {
            m_rx.remove(0, 1);
            continue;
        }
        m_rx.remove(0, need);
        message.error = error;
        if (error != SessionOk) {
            if (m_messages.size() >= 32) {
                m_messages.remove(0);
            }
            m_messages.append(message);
            continue;
        }
        stamp(&message);
        if (m_messages.size() >= 32) {
            m_messages.remove(0);
        }
        m_messages.append(message);
        m_pending.active = false;
        clearRetransmit();
        setLinkState(LinkStateUp);
        setLastError(SessionOk);
        return SessionOk;
    }
    setLastError(SessionNeedMore);
    return SessionNeedMore;
}

bool ModbusRtuSession::takeMessage(ModbusMessage* out)
{
    if (out == 0 || m_messages.isEmpty()) {
        return false;
    }
    *out = m_messages.takeFirst();
    return true;
}

SessionTick ModbusRtuSession::onTick(qint64 nowMs)
{
    SessionTick tick = tickRetransmit(nowMs);
    if (tick.error == SessionRetryExceeded) {
        m_pending.active = false;
    }
    return tick;
}

}  // namespace protocol
}  // namespace arp
