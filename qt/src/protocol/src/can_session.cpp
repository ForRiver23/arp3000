#include "arp/protocol/can_session.h"

#include "byte_util.h"
#include "receive_buffer.h"

#include <cstring>

namespace arp {
namespace protocol {

namespace {

// 串行化的 CAN 帧：起始字节 CA、标志（bit0 扩展帧、bit1 远程帧）、4 字节标识、DLC，其后是数据。
const quint8 kCanStart = 0xCA;
const int kCanHeader = 7;
// 标志字节只定义了 bit0（扩展帧）和 bit1（远程帧）；其余位不为 0 的不是帧头。
const quint8 kCanFlagsMask = 0x03;
// 未被上层取走的帧队列与收缓冲上限，避免总线持续灌入噪声导致内存无限增长。
const int kMaxCanFrames = 4096;
const int kMaxCanRxBytes = 8192;

}  // namespace

CanFrame::CanFrame()
    : identifier(0)
    , extended(false)
    , remote(false)
    , dlc(0)
    , PARACANMODE(0)
    , PARACANSPEED(0)
    , role(RoleNone)
    , channel(-1)
    , error(SessionOk)
{
    for (int i = 0; i < 8; ++i) {
        data[i] = 0;
    }
}

CanSession::CanSession(const ProtocolName& name)
    : Session(name)
    , m_pendingId(0)
    , m_rx()
    , m_frames()
    , m_frameHead(0)
{
}

SessionError CanSession::encode(const CanFrame& frame, qint64 nowMs, bool expectReply, QByteArray* out)
{
    if (out == 0) {
        return SessionRejected;
    }
    if (!canReady()) {
        setLastError(SessionNotConfigured);
        return SessionNotConfigured;
    }
    if (frame.dlc > 8) {
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    const CanLink& link = commPort().can;
    if (frame.extended != link.extended()) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (frame.identifier > canIdentifierMask(link.PARACANMODE)) {
        setLastError(SessionRejected);
        return SessionRejected;
    }
    if (frame.channel >= 0 && static_cast<quint32>(frame.channel) != frame.identifier) {
        setLastError(SessionUnexpected);
        return SessionUnexpected;
    }
    if (expectReply && hasOutstanding()) {
        setLastError(SessionBusy);
        return SessionBusy;
    }
    QByteArray bytes;
    appendByte(&bytes, 0xCA);
    quint8 flags = 0;
    if (frame.extended) {
        flags = static_cast<quint8>(flags | 0x01);
    }
    if (frame.remote) {
        flags = static_cast<quint8>(flags | 0x02);
    }
    appendByte(&bytes, flags);
    appendByte(&bytes, static_cast<quint8>((frame.identifier >> 24) & 0xFF));
    appendByte(&bytes, static_cast<quint8>((frame.identifier >> 16) & 0xFF));
    appendByte(&bytes, static_cast<quint8>((frame.identifier >> 8) & 0xFF));
    appendByte(&bytes, static_cast<quint8>(frame.identifier & 0xFF));
    appendByte(&bytes, frame.dlc);
    if (!frame.remote) {
        for (int i = 0; i < frame.dlc; ++i) {
            appendByte(&bytes, frame.data[i]);
        }
    }
    *out = bytes;
    if (expectReply) {
        armRetransmit(bytes, nowMs);
        m_pendingId = frame.identifier;
        if (linkState() != LinkStateUp) {
            setLinkState(LinkStateOpening);
        }
    } else if (linkState() != LinkStateTimeout) {
        setLinkState(LinkStateUp);
    }
    setLastError(SessionOk);
    return SessionOk;
}

SessionError CanSession::feed(const QByteArray& bytes)
{
    m_rx.append(bytes);
    const quint8* data = reinterpret_cast<const quint8*>(m_rx.constData());
    const int size = m_rx.size();
    int pos = 0;
    SessionError status = SessionOk;
    while (pos < size) {
        if (data[pos] != kCanStart) {
            // 找下一个帧头，不逐字节删除。
            const void* next = std::memchr(data + pos, kCanStart, static_cast<size_t>(size - pos));
            pos = next == 0 ? size : static_cast<int>(static_cast<const quint8*>(next) - data);
            continue;
        }
        if (size - pos < kCanHeader) {
            status = SessionNeedMore;
            break;
        }
        const quint8* head = data + pos;
        const quint8 flags = head[1];
        const quint8 dlc = head[6];
        if ((flags & ~kCanFlagsMask) != 0) {
            // 噪声里的 CA：当成帧头按 DLC 收下去，会吞掉后面的真帧，还多出一个假帧。从下一个字节再找。
            ++pos;
            continue;
        }
        if (dlc > 8) {
            if (m_frames.size() - m_frameHead < kMaxCanFrames) {
                CanFrame frame;
                frame.error = SessionBadLength;
                frame.dlc = dlc;
                m_frames.append(frame);
            }
            ++pos;
            continue;
        }
        const bool remote = (flags & 0x02) != 0;
        const int total = remote ? kCanHeader : kCanHeader + dlc;
        if (size - pos < total) {
            status = SessionNeedMore;
            break;
        }
        const quint32 identifier
            = (static_cast<quint32>(head[2]) << 24) | (static_cast<quint32>(head[3]) << 16)
              | (static_cast<quint32>(head[4]) << 8) | static_cast<quint32>(head[5]);
        CanFrame frame;
        frame.identifier = identifier;
        frame.extended = (flags & 0x01) != 0;
        frame.remote = remote;
        frame.dlc = dlc;
        if (!remote) {
            for (int i = 0; i < dlc; ++i) {
                frame.data[i] = head[kCanHeader + i];
            }
        }
        frame.PARACANMODE = commPort().can.PARACANMODE;
        frame.PARACANSPEED = commPort().can.PARACANSPEED;
        frame.channel = static_cast<int>(identifier);
        const bool modeMatch = frame.extended == commPort().can.extended();
        const bool widthMatch = identifier <= canIdentifierMask(commPort().can.PARACANMODE);
        if (!modeMatch) {
            frame.error = SessionUnexpected;
        } else if (!widthMatch) {
            frame.error = SessionRejected;
        }
        if (m_frames.size() - m_frameHead < kMaxCanFrames) {
            m_frames.append(frame);
        }
        pos += total;
        // 远程帧不带数据，不是应答：可能是本端发出的请求回环，或别的节点的同标识请求。
        if (frame.error == SessionOk && !remote && hasOutstanding() && identifier == m_pendingId) {
            clearRetransmit();
            setLinkState(LinkStateUp);
        }
    }
    consumeFront(&m_rx, pos);
    if (m_rx.size() > kMaxCanRxBytes) {
        m_rx.clear();
    }
    setLastError(status);
    return status;
}

bool CanSession::takeFrame(CanFrame* out)
{
    return takeQueued(&m_frames, &m_frameHead, out);
}

SessionTick CanSession::onTick(qint64 nowMs)
{
    SessionTick tick = tickRetransmit(nowMs);
    if (tick.error == SessionRetryExceeded) {
        m_pendingId = 0;
    }
    return tick;
}

void CanSession::cancelOutstanding()
{
    m_pendingId = 0;
    m_rx.clear();
    clearRetransmit();
}

}  // namespace protocol
}  // namespace arp
