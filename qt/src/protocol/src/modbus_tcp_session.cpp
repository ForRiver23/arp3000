#include "arp/protocol/modbus_tcp_session.h"

#include "byte_util.h"
#include "modbus_codec.h"
#include "receive_buffer.h"

namespace arp {
namespace protocol {

namespace {

// MBAP 头：事务号 2、协议标识 2、长度 2 字节，其后是单元标识。
const int kMbapSize = 7;
const int kMinMbapLength = 2;
const int kMaxMbapLength = 254;

}  // namespace

ModbusTcpSession::ModbusTcpSession(const ProtocolName& name)
    : Session(name)
    , m_pending()
    , m_nextTransaction(1)
    , m_rx()
    , m_rxB()
    , m_messages()
    , m_messageHead(0)
{
}

SessionError ModbusTcpSession::bindRead(const ModbusPoint& point, ModbusFunction function,
                                        quint8 unitId, quint16 quantity, ModbusRequest* request)
{
    return modbusBindRead(point, function, unitId, quantity, request, true);
}

SessionError ModbusTcpSession::bindWriteCoils(const ModbusPoint& point, ModbusFunction function,
                                              quint8 unitId, const QVector<quint8>& coils,
                                              ModbusRequest* request)
{
    return modbusBindWriteCoils(point, function, unitId, coils, request, true);
}

SessionError ModbusTcpSession::bindWriteRegisters(const ModbusPoint& point, ModbusFunction function,
                                                  quint8 unitId, const QVector<quint16>& registers,
                                                  ModbusRequest* request)
{
    return modbusBindWriteRegisters(point, function, unitId, registers, request, true);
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
    if (message->exception || !message->hasAddress || message->error != SessionOk) {
        message->channel = m_pending.channel;
    }
    if (message->exception || message->error != SessionOk) {
        message->quantity = m_pending.quantity;
    }
    if (message->error != SessionOk) {
        // 格式不对的应答解不出完整内容：功能码按请求填，通道记日志时能说清是哪个点。
        message->function = m_pending.function;
    }
}

bool ModbusTcpSession::echoMatches(const ModbusMessage& message) const
{
    if (message.exception || !message.hasAddress) {
        return true;
    }
    if (message.channel != m_pending.channel) {
        return false;
    }
    if (message.function == ModbusWriteMultipleCoils
        || message.function == ModbusWriteMultipleRegisters) {
        return message.quantity == m_pending.quantity;
    }
    return true;
}

QByteArray* ModbusTcpSession::rxBufferForSide(int netSide)
{
    return netSide == NetSideB ? &m_rxB : &m_rx;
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
    // 上一次请求残留的半帧不得拼到新请求的应答前。
    m_rx.clear();
    m_rxB.clear();
    // Modbus TCP 没有串行广播概念，Unit ID 0 和 255（0xFF）都是合法单播地址，均应等待应答。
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
    setLastError(SessionOk);
    return SessionOk;
}

SessionError ModbusTcpSession::feed(const QByteArray& bytes, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    QByteArray* rxBuf = rxBufferForSide(netSide);
    if (!m_pending.active) {
        rxBuf->clear();
        return SessionOk;
    }
    rxBuf->append(bytes);
    const quint8* data = reinterpret_cast<const quint8*>(rxBuf->constData());
    const int size = rxBuf->size();
    int pos = 0;
    SessionError status = SessionOk;
    bool answered = false;
    while (!answered && size - pos >= kMbapSize) {
        const quint8* head = data + pos;
        // MBAP：协议标识必须为 0（Modbus）；长度 = 单元标识 1 字节 + PDU（1..253 字节）。
        // 不像 MBAP 头的位置不是帧头，向后挪一字节再找。
        const int protocolId = (static_cast<int>(head[2]) << 8) | head[3];
        const int length = (static_cast<int>(head[4]) << 8) | head[5];
        if (protocolId != 0 || length < kMinMbapLength || length > kMaxMbapLength) {
            ++pos;
            continue;
        }
        const int total = 6 + length;
        if (size - pos < total) {
            break;
        }
        ModbusMessage message;
        const SessionError error
            = decodeFrame(rxBuf->mid(pos, total), true, m_pending.quantity, &message);
        pos += total;
        // 事务号取自 MBAP 头，PDU 解不开时也要按它判断是不是本请求的应答。
        const quint16 transactionId = static_cast<quint16>((static_cast<int>(head[0]) << 8) | head[1]);
        message.error = error;
        if (transactionId != m_pending.transactionId) {
            // 别的请求（迟到的旧应答）：交出去记一笔，接着等本请求的应答；限制未消费积压防止失配洪泛耗尽内存。
            message.error = SessionTransactionMismatch;
            if (m_messages.size() - m_messageHead < 256) {
                m_messages.append(message);
            }
            continue;
        }
        if (error == SessionOk && message.slaveAddress != m_pending.slave) {
            message.error = SessionUnexpected;
        } else if (error == SessionOk && message.function != m_pending.function) {
            // 无论正常应答还是异常应答，功能码都必须与请求一致。
            message.error = SessionUnexpected;
        } else if (error == SessionOk && !echoMatches(message)) {
            message.error = SessionUnexpected;
        }
        // 事务号对上就是本请求的应答。内容不对（字节数为 0、与请求的数量不符、单元标识或功能码不对）时，
        // 重发只会得到同样的应答：照样结束本请求，错误随消息（带信号号）交给通道按单点处理，
        // 不重发、不拖到判链路超时（用户 2026-11-23「修modebus」）。
        stamp(&message);
        m_messages.append(message);
        m_pending.active = false;
        clearRetransmit();
        setLinkState(LinkStateUp);
        status = SessionOk;
        answered = true;
        break;
    }
    consumeFront(rxBuf, pos);
    if (answered) {
        (netSide == NetSideB ? m_rx : m_rxB).clear();
    } else {
        // 错误的应答已经作为消息交出；这里只说缓冲里还有没有半帧。
        status = rxBuf->isEmpty() ? SessionOk : SessionNeedMore;
    }
    setLastError(status);
    return status;
}

bool ModbusTcpSession::takeMessage(ModbusMessage* out)
{
    return takeQueued(&m_messages, &m_messageHead, out);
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
    if (netSide == NetSideA || netSide == NetSideB) {
        rxBufferForSide(netSide)->clear();
    }
    SessionTick tick = Session::notePathDown(netSide, nowMs);
    if (tick.error == SessionRetryExceeded) {
        m_pending.active = false;
    }
    return tick;
}

void ModbusTcpSession::cancelOutstanding()
{
    m_pending = Pending();
    m_rx.clear();
    m_rxB.clear();
    clearRetransmit();
}

}  // namespace protocol
}  // namespace arp
