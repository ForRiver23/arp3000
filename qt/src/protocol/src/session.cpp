#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

#if !defined(_MSC_VER)  /* MSVC 最低是 C++14，C++11 锁定由 g++ 检查 */
static_assert(__cplusplus == 201103L, "arp_protocol must be built as C++11");
#endif

Session::Session(const ProtocolName& name)
    : m_name(name)
    , m_port()
    , m_timeout()
    , m_state(LinkStateDown)
    , m_lastError(SessionOk)
    , m_outstanding()
    , m_sentAtMs(0)
    , m_attempts(0)
    , m_waiting(false)
    , m_multiSlaveBus(false)
    , m_dualBound(false)
    , m_dualBinding()
    , m_dual()
{
}

Session::~Session()
{
}

bool Session::hasOutstanding() const
{
    return m_waiting;
}

void Session::cancelOutstanding()
{
    clearRetransmit();
}

void Session::cancelUnsent()
{
    cancelOutstanding();
}

void Session::takeImmediateActions(QVector<YxFieldWrite>* writes, QVector<int>* closeSides)
{
    if (writes != 0) {
        writes->clear();
    }
    if (closeSides != 0) {
        closeSides->clear();
    }
}

LinkState Session::linkState() const
{
    return m_state;
}

SessionError Session::lastError() const
{
    return m_lastError;
}

const TimeoutConfig& Session::timeoutConfig() const
{
    return m_timeout;
}

void Session::setTimeoutConfig(const TimeoutConfig& config)
{
    m_timeout = config;
    if (m_timeout.ackTimeoutMs <= 0) {
        m_timeout.ackTimeoutMs = 100;
    }
    if (m_timeout.retryLimit < 0) {
        m_timeout.retryLimit = 0;
    }
    if (m_timeout.ackDelayMs < 0) {
        m_timeout.ackDelayMs = 0;
    }
    if (m_timeout.idleTimeoutMs < 0) {
        m_timeout.idleTimeoutMs = 0;
    }
}

const ProtocolName& Session::protocolName() const
{
    return m_name;
}

void Session::setProtocolName(const ProtocolName& name)
{
    m_name = name;
}

const CommPortLink& Session::commPort() const
{
    return m_port;
}

void Session::setCommPort(const CommPortLink& port)
{
    m_port = port;
    if (m_dualBound) {
        m_dual.updateLink(m_port.net);
    }
}

void Session::setDualNet(const DualNetBinding& binding)
{
    m_dualBinding = binding;
    if (m_dualBinding.protocolsId == 0) {
        m_dualBinding.protocolsId = m_name.protocolsId;
    }
    m_dualBound = true;
    m_dual.reset(m_port.net, m_dualBinding);
}

void Session::setSerialDualNet(const DualNetBinding& binding)
{
    m_dual.setSerialSides(true);
    setDualNet(binding);
}

const DualNetPath& Session::dualNet() const
{
    return m_dual;
}

DualNetPath& Session::dualNet()
{
    return m_dual;
}

DualNetPath& Session::dualNetPath()
{
    return m_dual;
}

QVector<int> Session::transmitSides() const
{
    return m_dual.transmitSides();
}

int Session::sendAttempts() const
{
    return m_waiting ? m_attempts : 0;
}

void Session::setLinkState(LinkState state)
{
    m_state = state;
}

void Session::setLastError(SessionError error)
{
    m_lastError = error;
}

void Session::armRetransmit(const QByteArray& frame, qint64 nowMs)
{
    m_outstanding = frame;
    m_sentAtMs = nowMs;
    m_attempts = 1;
    m_waiting = true;
}

void Session::clearRetransmit()
{
    m_outstanding.clear();
    m_sentAtMs = 0;
    m_attempts = 0;
    m_waiting = false;
}

Session::WaitPoll Session::pollOutstanding(qint64 nowMs, QByteArray* frame)
{
    if (!m_waiting) {
        return WaitNone;
    }
    if (!deadlineReached(nowMs, m_sentAtMs, m_timeout.ackTimeoutMs)) {
        return WaitHold;
    }
    if (m_attempts > m_timeout.retryLimit) {
        if (frame != 0) {
            *frame = m_outstanding;
        }
        m_outstanding.clear();
        m_sentAtMs = 0;
        m_attempts = 0;
        m_waiting = false;
        return WaitExhausted;
    }
    ++m_attempts;
    m_sentAtMs = nowMs;
    if (frame != 0) {
        *frame = m_outstanding;
    }
    return WaitResend;
}

SessionTick Session::tickRetransmit(qint64 nowMs)
{
    SessionTick tick;
    tick.linkState = m_state;
    tick.error = SessionOk;
    QByteArray frame;
    const WaitPoll poll = pollOutstanding(nowMs, &frame);
    if (m_dualBound && m_dual.enabled()) {
        // 双网：重发走当前的发送侧；超时后切到另一侧再发，另一侧也切不过去才判会话超时。
        if (poll == WaitResend) {
            appendTransmit(&tick, frame);
        } else if (poll == WaitExhausted && !recoverFromTimeout(frame, nowMs, &tick)) {
            setLinkState(LinkStateTimeout);
            setLastError(SessionRetryExceeded);
            tick.error = SessionRetryExceeded;
            tick.linkState = LinkStateTimeout;
        }
        return tick;
    }
    if (poll == WaitResend) {
        tick.sendFrames.append(frame);
    } else if (poll == WaitExhausted) {
        m_state = LinkStateTimeout;
        m_lastError = SessionRetryExceeded;
        tick.error = SessionRetryExceeded;
        tick.linkState = m_state;
    }
    return tick;
}

bool Session::transportReady() const
{
    if (!portIsOpen()) {
        return false;
    }
    if (m_dualBound && m_dual.enabled()) {
        return m_dual.hasUpSide();
    }
    return netLinkUsable(m_port.net);
}

bool Session::acceptSide(int netSide) const
{
    if (!m_dualBound || !m_dual.enabled() || netSide == NetSideNone) {
        return true;
    }
    if (!m_dual.sideUp(netSide)) {
        return false;
    }
    if (m_dual.mode() == DualRunSwitch && netSide != m_dual.active()) {
        return false;
    }
    return true;
}

void Session::appendTransmit(SessionTick* tick, const QByteArray& frame) const
{
    if (tick == 0) {
        return;
    }
    const QVector<int> sides = m_dual.transmitSides();
    if (sides.isEmpty()) {
        tick->sendFrames.append(frame);
        return;
    }
    for (int i = 0; i < sides.size(); ++i) {
        tick->sendFrames.append(frame);
        tick->netSides.append(sides.at(i));
    }
}

void Session::setMultiSlaveBus(bool multi)
{
    m_multiSlaveBus = multi;
}

bool Session::multiSlaveBus() const
{
    return m_multiSlaveBus;
}

void Session::clearSlaveTimeout()
{
    cancelOutstanding();
    if (m_state == LinkStateTimeout) {
        setLinkState(LinkStateUp);
    }
    setLastError(SessionOk);
}

bool Session::recoverFromTimeout(const QByteArray& frame, qint64 nowMs, SessionTick* tick)
{
    if (tick == 0 || !m_dualBound || !m_dual.enabled() || m_multiSlaveBus) {
        return false;
    }
    if (m_dual.mode() == DualRunParallel) {
        m_dual.markDown(NetSideA);
        m_dual.markDown(NetSideB);
        tick->yxWrites = m_dual.takeWrites();
        return false;
    }
    if (m_dual.mode() != DualRunSwitch) {
        return false;
    }
    const int failed = m_dual.active();
    const int standby = DualNetPath::other(failed);
    if (!m_dual.sideUp(standby)) {
        m_dual.markDown(failed);
        tick->yxWrites = m_dual.takeWrites();
        return false;
    }
    m_dual.markDown(failed);
    tick->yxWrites = m_dual.takeWrites();
    armRetransmit(frame, nowMs);
    appendTransmit(tick, frame);
    setLinkState(LinkStateOpening);
    tick->linkState = m_state;
    tick->error = SessionOk;
    return true;
}

SessionTick Session::notePathDown(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.error = SessionOk;
    tick.linkState = m_state;
    if (!m_dualBound || !m_dual.enabled() || (netSide != NetSideA && netSide != NetSideB)) {
        setLastError(SessionRejected);
        tick.error = SessionRejected;
        return tick;
    }
    const int wasActive = m_dual.active();
    const QByteArray frame = m_outstanding;
    const bool waiting = m_waiting;
    m_dual.markDown(netSide);
    tick.yxWrites = m_dual.takeWrites();
    if (!waiting) {
        return tick;
    }
    const bool switchActive = m_dual.mode() == DualRunSwitch && netSide == wasActive;
    const bool parallel = m_dual.mode() == DualRunParallel;
    if (!switchActive && !parallel) {
        return tick;
    }
    if (parallel && m_dual.hasUpSide()) {
        // 双网并行下请求已同时向两侧发出：单侧断开而对侧仍存活时保留原重发计时，不立即在存活侧重复重发在途命令。
        return tick;
    }
    clearRetransmit();
    if (m_dual.hasUpSide()) {
        armRetransmit(frame, nowMs);
        appendTransmit(&tick, frame);
        if (switchActive) {
            setLinkState(LinkStateOpening);
        }
        tick.linkState = m_state;
        return tick;
    }
    setLinkState(LinkStateTimeout);
    setLastError(SessionRetryExceeded);
    tick.error = SessionRetryExceeded;
    tick.linkState = m_state;
    return tick;
}

SessionTick Session::notePathUp(int netSide, qint64 nowMs)
{
    SessionTick tick;
    tick.linkState = m_state;
    if (!m_dualBound || !m_dual.enabled() || (netSide != NetSideA && netSide != NetSideB)) {
        setLastError(SessionRejected);
        tick.error = SessionRejected;
        return tick;
    }
    Q_UNUSED(nowMs);
    m_dual.markUp(netSide);
    tick.yxWrites = m_dual.takeWrites();
    tick.error = SessionOk;
    return tick;
}

const QByteArray& Session::outstandingFrame() const
{
    return m_outstanding;
}

qint64 Session::lastSendMs() const
{
    return m_waiting ? m_sentAtMs : 0;
}

}  // namespace protocol
}  // namespace arp
