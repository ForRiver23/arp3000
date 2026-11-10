#include "arp/protocol/modbus_tcp_session.h"

#include "byte_util.h"
#include "modbus_codec.h"

namespace arp {
namespace protocol {

ModbusTcpSession::ModbusTcpSession(const ProtocolName& name)
    : Session(name)
    , m_pending()
    , m_nextTransaction(1)
    , m_rx()
    , m_messages()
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
    return m_nextTransaction;
}

void ModbusTcpSession::stamp(ModbusMessage* message) const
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
    const quint16 transactionId = m_nextTransaction;
    QByteArray frame;
    const SessionError error = encodeRequest(request, transactionId, &frame);
    if (error != SessionOk) {
        setLastError(error);
        return error;
    }
    m_nextTransaction = static_cast<quint16>(m_nextTransaction == 65535 ? 1 : m_nextTransaction + 1);
    *out = frame;
    if (request.slaveAddress != 0) {
        armRetransmit(frame, nowMs);
        m_pending.active = true;
        m_pending.transactionId = transactionId;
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

SessionError ModbusTcpSession::feed(const QByteArray& bytes, int netSide)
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
    if (!m_pending.active) {
        m_rx.clear();
        return SessionOk;
    }
    while (m_rx.size() >= 6) {
        const int length = (static_cast<int>(at8(m_rx, 4)) << 8) | at8(m_rx, 5);
        if (length < 2 || length > 260) {
            m_rx.remove(0, 1);
            continue;
        }
        const int total = 6 + length;
        if (m_rx.size() < total) {
            setLastError(SessionNeedMore);
            return SessionNeedMore;
        }
        const QByteArray one = m_rx.left(total);
        m_rx.remove(0, total);
        ModbusMessage message;
        const SessionError error = decodeFrame(one, true, m_pending.quantity, &message);
        message.error = error;
        if (error == SessionOk && message.transactionId != m_pending.transactionId) {
            message.error = SessionTransactionMismatch;
        } else if (error == SessionOk && message.slaveAddress != m_pending.slave) {
            message.error = SessionUnexpected;
        } else if (error == SessionOk && !message.exception && message.function != m_pending.function) {
            message.error = SessionUnexpected;
        }
        if (m_messages.size() >= 32) {
            m_messages.remove(0);
        }
        if (message.error == SessionOk) {
            stamp(&message);
            m_messages.append(message);
            m_pending.active = false;
            clearRetransmit();
            setLinkState(LinkStateUp);
            setLastError(SessionOk);
            return SessionOk;
        }
        m_messages.append(message);
        setLastError(message.error);
    }
    if (m_rx.isEmpty()) {
        setLastError(SessionOk);
        return SessionOk;
    }
    setLastError(SessionNeedMore);
    return SessionNeedMore;
}

bool ModbusTcpSession::takeMessage(ModbusMessage* out)
{
    if (out == 0 || m_messages.isEmpty()) {
        return false;
    }
    *out = m_messages.takeFirst();
    return true;
}

SessionTick ModbusTcpSession::onTick(qint64 nowMs)
{
    if (!dualNet().enabled()) {
        SessionTick tick = tickRetransmit(nowMs);
        if (tick.error == SessionRetryExceeded) {
            m_pending.active = false;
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
            m_pending.active = false;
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
        m_pending.active = false;
    }
    return tick;
}

}  // namespace protocol
}  // namespace arp
