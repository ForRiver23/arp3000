#include "arp/protocol/modbus_tcp_session.h"

#include "byte_util.h"
#include "modbus_codec.h"

namespace arp {
namespace protocol {

ModbusTcpSession::ModbusTcpSession(const ProtocolName& name)
    : Session(name)
    , pending_()
    , nextTransaction_(1)
    , rx_()
    , messages_()
{
}

SessionError ModbusTcpSession::encodeRequest(const ModbusRequest& request, quint16 transactionId, QByteArray* out)
{
    return modbusEncodeTcpRequest(request, transactionId, out);
}

SessionError ModbusTcpSession::encodeResponse(const ModbusMessage& message, quint16 transactionId, QByteArray* out)
{
    return modbusEncodeTcpResponse(message, transactionId, out);
}

SessionError ModbusTcpSession::decodeFrame(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out)
{
    return modbusDecodeTcp(frame, asResponse, expectQuantity, out);
}

quint16 ModbusTcpSession::nextTransactionId() const
{
    return nextTransaction_;
}

void ModbusTcpSession::stamp(ModbusMessage* message) const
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

SessionError ModbusTcpSession::sendRequest(const ModbusRequest& request, qint64 nowMs, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!transportReady()) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    const quint16 transactionId = nextTransaction_;
    QByteArray frame;
    const SessionError error = encodeRequest(request, transactionId, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    nextTransaction_ = static_cast<quint16>(nextTransaction_ == 65535 ? 1 : nextTransaction_ + 1);
    *out = frame;
    if (request.slaveAddress != 0) {
        armRetransmit(frame, nowMs);
        pending_.active = true;
        pending_.transactionId = transactionId;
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

SessionError ModbusTcpSession::feed(const QByteArray& bytes, int netSide)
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
    if (!pending_.active) {
        rx_.clear();
        return SessionOk;
    }
    while (rx_.size() >= 6) {
        const int length = (static_cast<int>(at8(rx_, 4)) << 8) | at8(rx_, 5);
        if (length < 2 || length > 260) {
            rx_.remove(0, 1);
            continue;
        }
        const int total = 6 + length;
        if (rx_.size() < total) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        const QByteArray one = rx_.left(total);
        rx_.remove(0, total);
        ModbusMessage message;
        const SessionError error = decodeFrame(one, true, pending_.quantity, &message);
        message.error = error;
        if (error == SessionOk && message.transactionId != pending_.transactionId) {
            message.error = SessionTransactionMismatch;
        } else if (error == SessionOk && message.slaveAddress != pending_.slave) {
            message.error = SessionUnexpected;
        } else if (error == SessionOk && !message.exception && message.function != pending_.function) {
            message.error = SessionUnexpected;
        }
        if (messages_.size() >= 32) {
            messages_.remove(0);
        }
        if (message.error == SessionOk) {
            stamp(&message);
            messages_.append(message);
            pending_.active = false;
            clearRetransmit();
            setLinkState(LinkStateUp);
            setLastError(SessionOk);
            return SessionOk;
        }
        messages_.append(message);
        setLastError(message.error);
    }
    if (rx_.isEmpty()) {
        setLastError(SessionOk);
        return SessionOk;
    }
    setLastError(SessionNeedMore);
    return SessionNeedMore;
}

bool ModbusTcpSession::takeMessage(ModbusMessage* out)
{
    if (out == 0 || messages_.isEmpty()) {
        return false;
    }
    *out = messages_.takeFirst();
    return true;
}

SessionTick ModbusTcpSession::onTick(qint64 nowMs)
{
    if (!dualNet().enabled()) {
        SessionTick tick = tickRetransmit(nowMs);
        if (tick.error == SessionRetryExceeded) {
            pending_.active = false;
        }
        return tick;
    }
    QByteArray frame;
    const WaitPoll poll = pollOutstanding(nowMs, &frame);
    SessionTick tick;
    tick.error = SessionOk;
    tick.linkState = linkState();
    if (poll == WaitResend) {
        appendTransmit(&tick, frame);
    } else if (poll == WaitExhausted) {
        if (!recoverFromTimeout(frame, nowMs, &tick)) {
            pending_.active = false;
            setLinkState(LinkStateTimeout);
            setLastError(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
            tick.linkState = LinkStateTimeout;
        }
    }
    return tick;
}

SessionTick ModbusTcpSession::notePathDown(int netSide, qint64 nowMs)
{
    SessionTick tick = Session::notePathDown(netSide, nowMs);
    if (tick.error == SessionRetryExceeded) {
        pending_.active = false;
    }
    return tick;
}

}  // namespace protocol
}  // namespace arp
