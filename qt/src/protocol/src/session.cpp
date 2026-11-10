#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
static_assert(__cplusplus == 201103L, "arp_protocol must be built as C++11");
#endif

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
    , dualBound_(false)
    , dualBinding_()
    , dual_()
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
    if (dualBound_) {
        dual_.updateLink(port_.net);
    }
}

void Session::setDualNet(const DualNetBinding& binding)
{
    dualBinding_ = binding;
    if (dualBinding_.protocolsId == 0) {
        dualBinding_.protocolsId = name_.protocolsId;
    }
    dualBound_ = true;
    dual_.reset(port_.net, dualBinding_);
}

const DualNetPath& Session::dualNet() const
{
    return dual_;
}

DualNetPath& Session::dualNet()
{
    return dual_;
}

DualNetPath& Session::dualNetPath()
{
    return dual_;
}

QVector<int> Session::transmitSides() const
{
    return dual_.transmitSides();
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

Session::WaitPoll Session::pollOutstanding(qint64 nowMs, QByteArray* frame)
{
    if (!waiting_) {
        return WaitNone;
    }
    if (!deadlineReached(nowMs, sentAtMs_, timeout_.ackTimeoutMs)) {
        return WaitHold;
    }
    if (attempts_ > timeout_.retryLimit) {
        if (frame != 0) {
            *frame = outstanding_;
        }
        outstanding_.clear();
        sentAtMs_ = 0;
        attempts_ = 0;
        waiting_ = false;
        return WaitExhausted;
    }
    ++attempts_;
    sentAtMs_ = nowMs;
    if (frame != 0) {
        *frame = outstanding_;
    }
    return WaitResend;
}

SessionTick Session::tickRetransmit(qint64 nowMs)
{
    SessionTick tick;
    tick.linkState = state_;
    tick.error = SessionOk;
    QByteArray frame;
    const WaitPoll poll = pollOutstanding(nowMs, &frame);
    if (poll == WaitResend) {
        tick.sendFrames.append(frame);
    } else if (poll == WaitExhausted) {
        state_ = LinkStateTimeout;
        lastError_ = SessionRetryExceeded;
        tick.error = SessionRetryExceeded;
        tick.linkState = state_;
    }
    return tick;
}

bool Session::transportReady() const
{
    if (!portIsOpen()) {
        return false;
    }
    if (dualBound_ && dual_.enabled()) {
        return dual_.hasUpSide();
    }
    return netLinkUsable(port_.net);
}

bool Session::acceptSide(int netSide) const
{
    if (!dualBound_ || !dual_.enabled() || netSide == NetSideNone) {
        return true;
    }
    if (!dual_.sideUp(netSide)) {
        return false;
    }
    if (dual_.mode() == DualRunSwitch && netSide != dual_.active()) {
        return false;
    }
    return true;
}

void Session::appendTransmit(SessionTick* tick, const QByteArray& frame) const
{
    if (tick == 0) {
        return;
    }
    const QVector<int> sides = dual_.transmitSides();
    if (sides.isEmpty()) {
        tick->sendFrames.append(frame);
        return;
    }
    for (int i = 0; i < sides.size(); ++i) {
        tick->sendFrames.append(frame);
        tick->netSides.append(sides.at(i));
    }
}

bool Session::recoverFromTimeout(const QByteArray& frame, qint64 nowMs, SessionTick* tick)
{
    if (tick == 0 || !dualBound_ || !dual_.enabled()) {
        return false;
    }
    if (dual_.mode() == DualRunParallel) {
        dual_.markDown(NetSideA);
        dual_.markDown(NetSideB);
        tick->yxWrites = dual_.takeWrites();
        return false;
    }
    if (dual_.mode() != DualRunSwitch) {
        return false;
    }
    const int failed = dual_.active();
    const int standby = DualNetPath::other(failed);
    if (!dual_.sideUp(standby)) {
        dual_.markDown(failed);
        tick->yxWrites = dual_.takeWrites();
        return false;
    }
    dual_.markDown(failed);
    tick->yxWrites = dual_.takeWrites();
    armRetransmit(frame, nowMs);
    appendTransmit(tick, frame);
    setLinkState(LinkStateOpening);
    tick->linkState = state_;
    tick->error = SessionOk;
    return true;
}

SessionTick Session::notePathDown(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    tick.linkState = state_;
    if (!dualBound_ || !dual_.enabled() || (netSide != NetSideA && netSide != NetSideB)) {
        setLastError(SessionRejected);
        tick.error = SessionRejected;
        return tick;
    }
    const int wasActive = dual_.active();
    const QByteArray frame = outstanding_;
    const bool waiting = waiting_;
    dual_.markDown(netSide);
    tick.yxWrites = dual_.takeWrites();
    if (!waiting) {
        return tick;
    }
    const bool switchActive = dual_.mode() == DualRunSwitch && netSide == wasActive;
    const bool parallel = dual_.mode() == DualRunParallel;
    if (!switchActive && !parallel) {
        return tick;
    }
    clearRetransmit();
    if (dual_.hasUpSide()) {
        armRetransmit(frame, nowMs);
        appendTransmit(&tick, frame);
        if (switchActive) {
            setLinkState(LinkStateOpening);
        }
        tick.linkState = state_;
        return tick;
    }
    setLinkState(LinkStateTimeout);
    setLastError(SessionRetryExceeded);
    tick.error = SessionRetryExceeded;
    tick.linkState = state_;
    return tick;
}

SessionTick Session::notePathUp(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.linkState = state_;
    if (!dualBound_ || !dual_.enabled() || (netSide != NetSideA && netSide != NetSideB)) {
        setLastError(SessionRejected);
        tick.error = SessionRejected;
        return tick;
    }
    Q_UNUSED(nowMs);
    dual_.markUp(netSide);
    tick.yxWrites = dual_.takeWrites();
    tick.error = SessionOk;
    return tick;
}

const QByteArray& Session::outstandingFrame() const
{
    return outstanding_;
}

}  // namespace protocol
}  // namespace arp
