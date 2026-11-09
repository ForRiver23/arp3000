#ifndef ARP_PROTOCOL_SESSION_H
#define ARP_PROTOCOL_SESSION_H

#include "arp/protocol/port_link.h"
#include "arp/protocol/types.h"

namespace arp {
namespace protocol {

// 前置规约会话：编码、解码、超时、重发、链路状态。不负责套接字和串口驱动。
class Session {
public:
    virtual ~Session();
    virtual SessionTick onTick(qint64 nowMs) = 0;
    virtual bool hasOutstanding() const;

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    LinkState linkState() const;
    SessionError lastError() const;
    const TimeoutConfig& timeoutConfig() const;
    void setTimeoutConfig(const TimeoutConfig& config);
    const ProtocolName& protocolName() const;
    void setProtocolName(const ProtocolName& name);
    const CommPortLink& commPort() const;
    void setCommPort(const CommPortLink& port);
    int sendAttempts() const;

protected:
    explicit Session(const ProtocolName& name);

    void setLinkState(LinkState state);
    void setLastError(SessionError error);
    void armRetransmit(const QByteArray& frame, qint64 nowMs);
    void clearRetransmit();
    SessionTick tickRetransmit(qint64 nowMs);
    const QByteArray& outstandingFrame() const;

    bool portIsOpen() const
    {
        return commPortOpen(port_);
    }
    bool serialReady() const
    {
        return portIsOpen() && serialLinkUsable(port_.serial);
    }
    bool netReady() const
    {
        return portIsOpen() && netLinkUsable(port_.net);
    }
    bool canReady() const
    {
        return portIsOpen() && canLinkUsable(port_.can);
    }

private:
    ProtocolName name_;
    CommPortLink port_;
    TimeoutConfig timeout_;
    LinkState state_;
    SessionError lastError_;
    QByteArray outstanding_;
    qint64 sentAtMs_;
    int attempts_;
    bool waiting_;
};

}  // namespace protocol
}  // namespace arp

#endif
