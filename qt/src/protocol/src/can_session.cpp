#include "arp/protocol/can_session.h"

#include "byte_util.h"

namespace arp {
namespace protocol {

CanFrame::CanFrame()
    : identifier(0)
    , extended(false)
    , remote(false)
    , dlc(0)
    , paraCanMode(0)
    , paraCanSpeed(0)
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
    , pendingId_(0)
    , rx_()
    , frames_()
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
    if (frame.identifier > canIdentifierMask(link.paraCanMode)) {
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
        pendingId_ = frame.identifier;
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
    if (!bytes.isEmpty()) {
        rx_.append(bytes);
    }
    if (rx_.size() > 64) {
        rx_.clear();
        setLastError(SessionBadLength);
        return SessionBadLength;
    }
    SessionError status = SessionOk;
    while (!rx_.isEmpty()) {
        if (at8(rx_, 0) != 0xCA) {
            rx_.remove(0, 1);
            continue;
        }
        if (rx_.size() < 7) {
            status = SessionNeedMore;
            break;
        }
        const quint8 flags = at8(rx_, 1);
        const quint8 dlc = at8(rx_, 6);
        if (dlc > 8) {
            CanFrame frame;
            frame.error = SessionBadLength;
            frame.dlc = dlc;
            if (frames_.size() >= 32) {
                frames_.remove(0);
            }
            frames_.append(frame);
            rx_.remove(0, 1);
            continue;
        }
        const bool remote = (flags & 0x02) != 0;
        const int total = remote ? 7 : 7 + dlc;
        if (rx_.size() < total) {
            status = SessionNeedMore;
            break;
        }
        const quint32 identifier = (static_cast<quint32>(at8(rx_, 2)) << 24)
            | (static_cast<quint32>(at8(rx_, 3)) << 16)
            | (static_cast<quint32>(at8(rx_, 4)) << 8)
            | static_cast<quint32>(at8(rx_, 5));
        CanFrame frame;
        frame.identifier = identifier;
        frame.extended = (flags & 0x01) != 0;
        frame.remote = remote;
        frame.dlc = dlc;
        if (!remote) {
            for (int i = 0; i < dlc; ++i) {
                frame.data[i] = at8(rx_, 7 + i);
            }
        }
        frame.paraCanMode = commPort().can.paraCanMode;
        frame.paraCanSpeed = commPort().can.paraCanSpeed;
        frame.channel = static_cast<int>(identifier);
        const bool modeMatch = frame.extended == commPort().can.extended();
        const bool widthMatch = identifier <= canIdentifierMask(commPort().can.paraCanMode);
        if (!modeMatch) {
            frame.error = SessionUnexpected;
        } else if (!widthMatch) {
            frame.error = SessionRejected;
        }
        if (frames_.size() >= 32) {
            frames_.remove(0);
        }
        frames_.append(frame);
        rx_.remove(0, total);
        if (frame.error == SessionOk && hasOutstanding() && identifier == pendingId_) {
            clearRetransmit();
            setLinkState(LinkStateUp);
        }
    }
    setLastError(status);
    return status;
}

bool CanSession::takeFrame(CanFrame* out)
{
    if (out == 0 || frames_.isEmpty()) {
        return false;
    }
    *out = frames_.takeFirst();
    return true;
}

SessionTick CanSession::onTick(qint64 nowMs)
{
    return tickRetransmit(nowMs);
}

}  // namespace protocol
}  // namespace arp
