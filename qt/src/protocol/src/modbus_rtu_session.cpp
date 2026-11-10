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
    , pending_()
    , rx_()
    , messages_()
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
    message->role = pending_.role;
    message->signalId = pending_.signalId;
    message->channelType = pending_.channelType;
    if (message->exception || !message->hasAddress) {
        message->channel = pending_.channel;
    }
    if (message->exception) {
        message->quantity = pending_.quantity;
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
        pending_.active = true;
        pending_.slave = request.slaveAddress;
        pending_.function = request.function;
        pending_.channel = request.channel;
        pending_.quantity = request.quantity;
        pending_.role = request.role;
        pending_.signalId = request.signalId;
        pending_.channelType = request.channelType;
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
        rx_.append(bytes);
    }
    if (rx_.size() > 512) {
        rx_.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    if (!pending_.active) {
        rx_.clear();
        return SessionOk;
    }
    while (!rx_.isEmpty()) {
        if (rx_.size() < 2) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        if (at8(rx_, 0) != pending_.slave) {
            rx_.remove(0, 1);
            continue;
        }
        const quint8 functionByte = at8(rx_, 1);
        const quint8 base = static_cast<quint8>(functionByte & 0x7F);
        int need = -1;
        if ((functionByte & 0x80) != 0 && base == static_cast<quint8>(pending_.function)) {
            need = 5;
        } else if (functionByte == static_cast<quint8>(pending_.function)) {
            if (functionByte <= ModbusReadInputRegisters) {
                if (rx_.size() < 3) {
                    setLastError(SessionNeedMore);
                    return SessionNeedMore;
                }
                need = 5 + at8(rx_, 2);
            } else {
                need = 8;
            }
        }
        if (need < 5 || need > 256) {
            rx_.remove(0, 1);
            continue;
        }
        if (rx_.size() < need) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        const QByteArray one = rx_.left(need);
        ModbusMessage message;
        const SessionError error = decodeFrame(one, true, pending_.quantity, &message);
        if (error == SessionBadChecksum) {
            rx_.remove(0, 1);
            continue;
        }
        rx_.remove(0, need);
        message.error = error;
        if (error != SessionOk) {
            if (messages_.size() >= 32) {
                messages_.remove(0);
            }
            messages_.append(message);
            continue;
        }
        stamp(&message);
        if (messages_.size() >= 32) {
            messages_.remove(0);
        }
        messages_.append(message);
        pending_.active = false;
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
    if (out == 0 || messages_.isEmpty()) {
        return false;
    }
    *out = messages_.takeFirst();
    return true;
}

SessionTick ModbusRtuSession::onTick(qint64 nowMs)
{
    SessionTick tick = tickRetransmit(nowMs);
    if (tick.error == SessionRetryExceeded) {
        pending_.active = false;
    }
    return tick;
}

}  // namespace protocol
}  // namespace arp
