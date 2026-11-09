#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

static_assert(__cplusplus == 201103L, "arp_protocol must be built as C++11");

Session::Session(const ProtocolName& name)
    : name_(name)
    , port_()
    , timeout_()
    , state_(LinkStateDown)
    , lastError_(SessionOk)
    , outstanding_()
    , sentAtMs_(0)
    , attempts_(0)
    , waiting_(false)
{
}

Session::~Session()
{
}

bool Session::hasOutstanding() const
{
    return waiting_;
}

LinkState Session::linkState() const
{
    return state_;
}

SessionError Session::lastError() const
{
    return lastError_;
}

const TimeoutConfig& Session::timeoutConfig() const
{
    return timeout_;
}

void Session::setTimeoutConfig(const TimeoutConfig& config)
{
    timeout_ = config;
    if (timeout_.ackTimeoutMs < 0) {
        timeout_.ackTimeoutMs = 0;
    }
    if (timeout_.retryLimit < 0) {
        timeout_.retryLimit = 0;
    }
    if (timeout_.ackDelayMs < 0) {
        timeout_.ackDelayMs = 0;
    }
    if (timeout_.idleTimeoutMs < 0) {
        timeout_.idleTimeoutMs = 0;
    }
}

const ProtocolName& Session::protocolName() const
{
    return name_;
}

void Session::setProtocolName(const ProtocolName& name)
{
    name_ = name;
}

const CommPortLink& Session::commPort() const
{
    return port_;
}

void Session::setCommPort(const CommPortLink& port)
{
    port_ = port;
}

int Session::sendAttempts() const
{
    return waiting_ ? attempts_ : 0;
}

void Session::setLinkState(LinkState state)
{
    state_ = state;
}

void Session::setLastError(SessionError error)
{
    lastError_ = error;
}

void Session::armRetransmit(const QByteArray& frame, qint64 nowMs)
{
    outstanding_ = frame;
    sentAtMs_ = nowMs;
    attempts_ = 1;
    waiting_ = true;
}

void Session::clearRetransmit()
{
    outstanding_.clear();
    sentAtMs_ = 0;
    attempts_ = 0;
    waiting_ = false;
}

SessionTick Session::tickRetransmit(qint64 nowMs)
{
    SessionTick tick;
    tick.linkState = state_;
    tick.error = SessionOk;
    if (!waiting_) {
        return tick;
    }
    if (!deadlineReached(nowMs, sentAtMs_, timeout_.ackTimeoutMs)) {
        return tick;
    }
    if (attempts_ > timeout_.retryLimit) {
        waiting_ = false;
        outstanding_.clear();
        attempts_ = 0;
        state_ = LinkStateTimeout;
        lastError_ = SessionRetryExceeded;
        tick.error = SessionRetryExceeded;
        tick.linkState = state_;
        return tick;
    }
    ++attempts_;
    sentAtMs_ = nowMs;
    tick.sendFrames.append(outstanding_);
    tick.linkState = state_;
    return tick;
}

const QByteArray& Session::outstandingFrame() const
{
    return outstanding_;
}

}  // namespace protocol
}  // namespace arp
