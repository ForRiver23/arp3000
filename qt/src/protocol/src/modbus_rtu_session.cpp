#include "arp/protocol/modbus_rtu_session.h"

#include "byte_util.h"
#include "modbus_codec.h"
#include "receive_buffer.h"

#include <cstring>

namespace arp {
namespace protocol {

namespace {

const int kMaxRtuRxBytes = 512;

ModbusPoint makePoint(PointRole role, int channel, int channelType, qint64 signalId)
{
    ModbusPoint point;
    point.role = role;
    point.channel = channel;
    point.channelType = channelType;
    point.signalId = signalId;
    return point;
}

int expectedReadByteCount(int function, quint16 quantity)
{
    if (function == ModbusReadCoils || function == ModbusReadDiscreteInputs) {
        return (static_cast<int>(quantity) + 7) / 8;
    }
    return static_cast<int>(quantity) * 2;
}

}  // namespace

ModbusRtuSession::ModbusRtuSession(const ProtocolName& name)
    : Session(name)
    , m_pending()
    , m_drain(false)
    , m_drainUntilMs(0)
    , m_lastNowMs(0)
    , m_staleSlave(0)
    , m_staleFunction(0)
    , m_staleReadBytes(-1)
    , m_staleUntilMs(0)
    , m_sideStaleUntilMs{0, 0}
    , m_rx()
    , m_rxB()
    , m_messages()
    , m_messageHead(0)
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

// 本请求有了应答（正确的、异常应答或格式不对的）：结束等待，链路算通。
// 重发过的请求，重发那一次的应答可能还在路上，最晚在最后一次发出后一个应答超时内到：等到那时再发下一个请求。
// 以前从下一次 onTick 起再等一整个应答超时（缺省 15 秒），恢复太慢（用户 2026-11-23「修modebus」）。
void ModbusRtuSession::finishPending(int netSide)
{
    const bool wasRead = m_pending.function <= ModbusReadInputRegisters;
    m_pending.active = false;
    if (sendAttempts() > 1) {
        m_drain = true;
        m_drainUntilMs = lastSendMs() + timeoutConfig().ackTimeoutMs;
    } else if (wasRead && timeoutConfig().ackTimeoutMs > 0
               && dualNet().enabled() && dualNet().mode() == DualRunParallel
               && (netSide == NetSideA || netSide == NetSideB)) {
        const int other = DualNetPath::other(netSide);
        if (dualNet().sideUp(other)) {
            const int otherIdx = (other == NetSideB) ? 1 : 0;
            m_sideStaleUntilMs[otherIdx] = lastSendMs() + timeoutConfig().ackTimeoutMs;
        }
    }
    clearRetransmit();
    setLinkState(LinkStateUp);
}

QByteArray* ModbusRtuSession::rxBufferForSide(int netSide)
{
    return netSide == NetSideB ? &m_rxB : &m_rx;
}

bool ModbusRtuSession::hasOutstanding() const
{
    return Session::hasOutstanding() || m_drain;
}

// 写命令的应答回显请求的起始地址；功能码 15、16 还回显数量。
bool ModbusRtuSession::echoMatches(const ModbusMessage& message) const
{
    if (message.exception || !message.hasAddress) {
        return true;
    }
    if (message.channel != m_pending.channel) {
        return false;
    }
    if (message.function == ModbusWriteMultipleCoils || message.function == ModbusWriteMultipleRegisters) {
        return message.quantity == m_pending.quantity;
    }
    return true;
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
    m_lastNowMs = nowMs;
    if (m_drain && nowMs >= m_drainUntilMs) {
        m_drain = false;
    }
    if (m_staleReadBytes >= 0 && nowMs >= m_staleUntilMs) {
        m_staleReadBytes = -1;
    }
    for (int s = 0; s < 2; ++s) {
        if (m_sideStaleUntilMs[s] > 0 && nowMs >= m_sideStaleUntilMs[s]) {
            m_sideStaleUntilMs[s] = 0;
        }
    }
    if (hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    if (m_staleReadBytes >= 0 && nowMs < m_staleUntilMs
        && request.slaveAddress == m_staleSlave
        && static_cast<int>(request.function) == m_staleFunction
        && request.function <= ModbusReadInputRegisters
        && expectedReadByteCount(request.function, request.quantity) == m_staleReadBytes) {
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
    // 上一个请求留下的半截字节不能拼到这次的应答前面。
    m_rx.clear();
    m_rxB.clear();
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
    return feed(bytes, NetSideNone);
}

SessionError ModbusRtuSession::feed(const QByteArray& bytes, int netSide)
{
    if (!acceptSide(netSide)) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    QByteArray* rxBuf = rxBufferForSide(netSide);
    if (!m_pending.active) {
        // 没有在等应答时收到的字节（迟到的旧应答、线路噪声）都不用。
        rxBuf->clear();
        return SessionOk;
    }
    if ((netSide == NetSideA || netSide == NetSideB)
        && m_pending.function <= ModbusReadInputRegisters) {
        const int sideIdx = (netSide == NetSideB) ? 1 : 0;
        if (m_sideStaleUntilMs[sideIdx] > 0 && m_lastNowMs < m_sideStaleUntilMs[sideIdx]) {
            // 双主并行下另一侧已先完成上一笔请求，本侧旧应答窗口未过前丢弃模糊读字节防串点。
            rxBuf->clear();
            return SessionOk;
        }
    }
    rxBuf->append(bytes);
    const quint8* data = reinterpret_cast<const quint8*>(rxBuf->constData());
    const int size = rxBuf->size();
    int pos = 0;
    SessionError status = SessionNeedMore;
    while (size - pos >= 2) {
        if (data[pos] != m_pending.slave) {
            // 找下一个本从站地址字节。
            const void* next
                = std::memchr(data + pos + 1, m_pending.slave, static_cast<size_t>(size - pos - 1));
            pos = next == 0 ? size : static_cast<int>(static_cast<const quint8*>(next) - data);
            continue;
        }
        const quint8 functionByte = data[pos + 1];
        const quint8 base = static_cast<quint8>(functionByte & 0x7F);
        int need = -1;
        if ((functionByte & 0x80) != 0 && base == static_cast<quint8>(m_pending.function)) {
            need = 5;
        } else if (functionByte == static_cast<quint8>(m_pending.function)) {
            if (functionByte <= ModbusReadInputRegisters) {
                if (size - pos < 3) {
                    break;
                }
                need = 5 + data[pos + 2];
            } else {
                need = 8;
            }
        }
        if (need < 5 || need > 256) {
            ++pos;
            continue;
        }
        if (size - pos < need) {
            // 噪声里的假帧头（从站+读功能码+很大的字节数）会卡住收帧：若字节数与请求不符，且后面
            // 已经存在 CRC 校验通过的应答帧，则跳过当前噪声字节继续同步，不阻塞在半帧上。
            if (functionByte == static_cast<quint8>(m_pending.function)
                && functionByte <= ModbusReadInputRegisters
                && data[pos + 2] != expectedReadByteCount(m_pending.function, m_pending.quantity)) {
                bool foundLater = false;
                for (int k = pos + 1; k + 5 <= size; ++k) {
                    if (data[k] != m_pending.slave) {
                        continue;
                    }
                    const quint8 kFn = data[k + 1];
                    const quint8 kBase = static_cast<quint8>(kFn & 0x7F);
                    int kNeed = -1;
                    if ((kFn & 0x80) != 0 && kBase == static_cast<quint8>(m_pending.function)) {
                        kNeed = 5;
                    } else if (kFn == static_cast<quint8>(m_pending.function)) {
                        if (kFn <= ModbusReadInputRegisters) {
                            kNeed = 5 + data[k + 2];
                        } else {
                            kNeed = 8;
                        }
                    }
                    if (kNeed >= 5 && kNeed <= 256 && size - k >= kNeed) {
                        ModbusMessage probe;
                        if (decodeFrame(rxBuf->mid(k, kNeed), true, m_pending.quantity, &probe)
                            != SessionBadChecksum) {
                            foundLater = true;
                            break;
                        }
                    }
                }
                if (foundLater) {
                    ++pos;
                    continue;
                }
            }
            break;
        }
        ModbusMessage message;
        const SessionError error
            = decodeFrame(rxBuf->mid(pos, need), true, m_pending.quantity, &message);
        if (error == SessionBadChecksum) {
            // 地址字节碰巧出现在噪声里：校验不对就从下一个字节接着找。
            ++pos;
            continue;
        }
        pos += need;
        message.error = error;
        if (error == SessionOk && !echoMatches(message)) {
            // 写命令回显的地址或数量对不上：可能是上一个写命令迟到的应答，不算本请求的应答，接着等。
            message.error = SessionUnexpected;
            m_messages.append(message);
            continue;
        }
        // 校验对、从站和功能码也对上，就是本请求的应答。内容不对（字节数为 0、与请求的数量不符等）时，
        // 重发只会得到同样的应答：照样结束本请求，错误随消息（带信号号）交给通道按单点处理，
        // 不重发、不拖到判链路超时（用户 2026-11-23「修modebus」）。
        stamp(&message);
        m_messages.append(message);
        finishPending(netSide);
        status = SessionOk;
        break;
    }
    consumeFront(rxBuf, pos);
    if (rxBuf->size() > kMaxRtuRxBytes) {
        rxBuf->remove(0, rxBuf->size() - 256);
    }
    setLastError(status);
    return status;
}

bool ModbusRtuSession::takeMessage(ModbusMessage* out)
{
    return takeQueued(&m_messages, &m_messageHead, out);
}

SessionTick ModbusRtuSession::onTick(qint64 nowMs)
{
    m_lastNowMs = nowMs;
    if (m_drain && nowMs >= m_drainUntilMs) {
        m_drain = false;
    }
    if (m_staleReadBytes >= 0 && nowMs >= m_staleUntilMs) {
        m_staleReadBytes = -1;
    }
    for (int s = 0; s < 2; ++s) {
        if (m_sideStaleUntilMs[s] > 0 && nowMs >= m_sideStaleUntilMs[s]) {
            m_sideStaleUntilMs[s] = 0;
        }
    }
    SessionTick tick = tickRetransmit(nowMs);
    if (tick.error == SessionRetryExceeded) {
        m_pending.active = false;
    }
    return tick;
}

void ModbusRtuSession::cancelOutstanding()
{
    if (m_pending.active && Session::hasOutstanding() && timeoutConfig().ackTimeoutMs > 0
        && m_pending.function <= ModbusReadInputRegisters) {
        m_staleSlave = m_pending.slave;
        m_staleFunction = m_pending.function;
        m_staleReadBytes = expectedReadByteCount(m_pending.function, m_pending.quantity);
        m_staleUntilMs = lastSendMs() + timeoutConfig().ackTimeoutMs;
    }
    m_pending = Pending();
    m_drain = false;
    m_drainUntilMs = 0;
    m_rx.clear();
    m_rxB.clear();
    clearRetransmit();
}

void ModbusRtuSession::cancelUnsent()
{
    // 报文未能写入串口：总线上不存在迟到应答，直接彻底清理重发与在途状态，不置读防撞窗口。
    m_pending = Pending();
    m_drain = false;
    m_drainUntilMs = 0;
    m_rx.clear();
    m_rxB.clear();
    clearRetransmit();
}

}  // namespace protocol
}  // namespace arp
