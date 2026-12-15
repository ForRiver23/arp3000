#include "arp/front/session_driver.h"

#include "arp/protocol/dual_net.h"
#include "arp/protocol/session.h"
#include "arp/rtdb/rtdb_mng.h"

namespace arp {
namespace front {

namespace {

int sideIndexOf(int netSide)
{
    return netSide == protocol::NetSideB ? 1 : 0;
}

}  // namespace

SessionDriver::SessionDriver(protocol::Session* session, ByteTransport* transportA,
                             ByteTransport* transportB, QObject* parent)
    : QObject(parent),
      m_session(session),
      m_transports{transportA, transportB},
      m_sideOpen{false, false},
      m_tickTimer(),
      m_tickMs(kDefaultTickMs),
      m_running(false),
      m_stopping(false),
      m_started(false),
      m_lastState(protocol::LinkStateDown)
{
    m_tickTimer.setInterval(m_tickMs);
    connect(&m_tickTimer, SIGNAL(timeout()), this, SLOT(onTick()));

    const int sides[2] = {protocol::NetSideA, protocol::NetSideB};
    for (int i = 0; i < 2; ++i) {
        ByteTransport* transport = m_transports[i];
        if (transport == nullptr) {
            continue;
        }
        const int side = sides[i];
        connect(transport, &ByteTransport::bytesReceived, this,
                [this, side](const QByteArray& bytes) {
                    onBytes(side, bytes);
                });
        connect(transport, &ByteTransport::opened, this, [this, side]() {
            handleSideOpened(side);
        });
        connect(transport, &ByteTransport::disconnected, this, [this, side]() {
            handleSideClosed(side);
        });
        connect(transport, &ByteTransport::errorOccurred, this, [this, side](const QString& text) {
            emit transportError(side, text);
        });
    }
}

SessionDriver::~SessionDriver()
{
    m_tickTimer.stop();
}

void SessionDriver::setTickIntervalMs(int ms)
{
    m_tickMs = ms > 0 ? ms : kDefaultTickMs;
    m_tickTimer.setInterval(m_tickMs);
}

int SessionDriver::tickIntervalMs() const
{
    return m_tickMs;
}

void SessionDriver::start()
{
    if (m_running) {
        return;
    }
    m_running = true;
    m_tickTimer.start();
    const int sides[2] = {protocol::NetSideA, protocol::NetSideB};
    for (int i = 0; i < 2; ++i) {
        ByteTransport* transport = m_transports[i];
        if (transport == nullptr) {
            continue;
        }
        if (transport->isOpen()) {
            handleSideOpened(sides[i]);
        } else {
            transport->open();
        }
    }
}

void SessionDriver::stop()
{
    m_running = false;
    m_stopping = true;
    m_tickTimer.stop();
    for (int i = 0; i < 2; ++i) {
        if (m_transports[i] != nullptr) {
            m_transports[i]->close();
        }
    }
    m_stopping = false;
    m_started = false;
    checkLinkState();
}

bool SessionDriver::isRunning() const
{
    return m_running;
}

protocol::Session* SessionDriver::session() const
{
    return m_session;
}

ByteTransport* SessionDriver::transport(int netSide) const
{
    return m_transports[sideIndexOf(netSide)];
}

bool SessionDriver::sideOpen(int netSide) const
{
    return m_sideOpen[sideIndexOf(netSide)];
}

int SessionDriver::linkState() const
{
    return m_lastState;
}

bool SessionDriver::failoverOnBusTimeout()
{
    if (!dualEnabled() || m_session == nullptr) {
        return false;
    }
    const protocol::DualNetPath& dual = m_session->dualNet();
    if (dual.mode() != protocol::DualRunSwitch) {
        return false;
    }
    const int active = dual.active();
    const int standby = protocol::DualNetPath::other(active);
    if (!dual.sideUp(standby) || !sideOpen(standby)) {
        return false;
    }
    m_session->clearSlaveTimeout();
    writeTick(m_session->notePathDown(active, nowMs()));
    flushQueued();
    checkLinkState();
    return true;
}

void SessionDriver::takeQueued(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != nullptr) {
        frames->clear();
    }
    if (sides != nullptr) {
        sides->clear();
    }
}

void SessionDriver::afterFeed() {}

void SessionDriver::onOpened() {}

bool SessionDriver::writeFrame(const QByteArray& frame, int netSide)
{
    int side = netSide == protocol::NetSideB ? protocol::NetSideB : protocol::NetSideA;
    ByteTransport* target = transport(side);
    if (target == nullptr) {
        side = protocol::NetSideA;
        target = transport(side);
    }
    if (target == nullptr || target->write(frame) < 0) {
        return false;
    }
    emit trafficObserved(true, side, frame);
    return true;
}

bool SessionDriver::writeFrames(const QVector<QByteArray>& frames, const QVector<int>& sides)
{
    bool all = true;
    for (int i = 0; i < frames.size(); ++i) {
        const int side = i < sides.size() ? sides.at(i) : protocol::NetSideNone;
        if (!writeFrame(frames.at(i), side)) {
            all = false;
        }
    }
    return all;
}

bool SessionDriver::writeEncoded(protocol::SessionError error, const QByteArray& frame)
{
    if (error != protocol::SessionOk) {
        reportSessionError(error);
        return false;
    }
    bool anySent = false;
    if (!dualEnabled()) {
        anySent = writeFrame(frame, protocol::NetSideNone);
    } else {
        const QVector<int> sides = m_session->transmitSides();
        for (int i = 0; i < sides.size(); ++i) {
            if (writeFrame(frame, sides.at(i))) {
                anySent = true;
            }
        }
    }
    if (!anySent && m_session != nullptr) {
        // 帧未能写入任何传输侧：立即撤销刚布防的重发槽与在途状态，
        // 防止已回报 Rejected 的遥控/遥调在链路恢复后由 onTick 自动重发造成误控。
        m_session->cancelUnsent();
    }
    return anySent;
}

void SessionDriver::flushQueued()
{
    QVector<QByteArray> frames;
    QVector<int> sides;
    takeQueued(&frames, &sides);
    if (!frames.isEmpty()) {
        writeFrames(frames, sides);
    }
}

void SessionDriver::reportSessionError(protocol::SessionError error)
{
    if (error != protocol::SessionOk && error != protocol::SessionNeedMore) {
        emit sessionErrorRaised(static_cast<int>(error));
    }
}

qint64 SessionDriver::nowMs() const
{
    // 规约会话 t1/t2/t3、重发和超时判定统一用系统单调时钟，避免校时跳变引起全站误判断链或超时失效。
    return static_cast<qint64>(rtdb::RtdbMng::monotonicNowMs());
}

bool SessionDriver::dualEnabled() const
{
    return m_session->dualNet().enabled();
}

bool SessionDriver::anySideOpen() const
{
    return m_sideOpen[0] || m_sideOpen[1];
}

int SessionDriver::effectiveState() const
{
    // 没有会话在运行时（所有侧都断开），会话里残留的状态不再有效。
    if (!m_started) {
        return static_cast<int>(protocol::LinkStateDown);
    }
    return static_cast<int>(m_session->linkState());
}

void SessionDriver::checkLinkState()
{
    const int state = effectiveState();
    if (state != m_lastState) {
        m_lastState = state;
        emit linkStateChanged(state);
    }
}

void SessionDriver::writeTick(const protocol::SessionTick& tick)
{
    if (!tick.yxWrites.isEmpty()) {
        emit yxWritesReady(tick.yxWrites);
    }
    writeFrames(tick.sendFrames, tick.netSides);
    reportSessionError(tick.error);
    // 会话要求断开的一侧（如 IEC 104 切网后出故障的一侧）：
    // 断开后马上重连，对端那条连接的序号随之复位。
    for (int i = 0; i < tick.closeSides.size(); ++i) {
        ByteTransport* side = transport(tick.closeSides.at(i));
        if (side != nullptr && m_running) {
            side->close();
            side->open();
        }
    }
}

void SessionDriver::onTick()
{
    writeTick(m_session->onTick(nowMs()));
    flushQueued();
    checkLinkState();
}

void SessionDriver::onBytes(int netSide, const QByteArray& bytes)
{
    // 先报收到的字节，再交会话：会话随后发出的应答在监视里排在它后面。
    emit trafficObserved(false, netSide, bytes);
    reportSessionError(feedSession(bytes, nowMs(), netSide));
    afterFeed();
    flushQueued();
    // 若 feed() 中触发了双网切网或故障侧断链，立即执行回写与断链，不等下一次 onTick。
    QVector<protocol::YxFieldWrite> writes;
    QVector<int> closeSides;
    m_session->takeImmediateActions(&writes, &closeSides);
    if (!writes.isEmpty()) {
        emit yxWritesReady(writes);
    }
    for (int i = 0; i < closeSides.size(); ++i) {
        ByteTransport* side = transport(closeSides.at(i));
        if (side != nullptr && m_running) {
            side->close();
            side->open();
        }
    }
    checkLinkState();
}

void SessionDriver::handleSideOpened(int netSide)
{
    const int index = sideIndexOf(netSide);
    if (m_sideOpen[index]) {
        return;
    }
    m_sideOpen[index] = true;
    emit sideChanged(netSide, true);

    const qint64 now = nowMs();
    if (dualEnabled()) {
        const int other = protocol::DualNetPath::other(netSide);
        const bool otherPending =
            m_transports[sideIndexOf(other)] != nullptr && !m_sideOpen[sideIndexOf(other)];
        if (!m_started && otherPending) {
            // 首次启动时另一侧尚未连上：先抑制第一拍中把未连侧误报成 1 的状态遥信，
            // 待紧接着将未连侧记为断开后再对外发出唯一一份真实状态，消除启动 1->0->1 假变位。
            protocol::SessionTick upTick = m_session->notePathUp(netSide, now);
            upTick.yxWrites.clear();
            writeTick(upTick);
            writeTick(m_session->notePathDown(other, now));
        } else {
            writeTick(m_session->notePathUp(netSide, now));
            if (otherPending) {
                writeTick(m_session->notePathDown(other, now));
            }
        }
    }
    if (!m_started) {
        m_started = true;
        onOpened();
        emit transportOpened();
    }
    flushQueued();
    checkLinkState();
}

void SessionDriver::handleSideClosed(int netSide)
{
    const int index = sideIndexOf(netSide);
    if (!m_sideOpen[index]) {
        return;
    }
    m_sideOpen[index] = false;
    if (m_stopping) {
        // 主动停机（如热备降备待命）不写断网遥信、不触发通道置 IV 回调。
        return;
    }
    emit sideChanged(netSide, false);

    if (dualEnabled()) {
        writeTick(m_session->notePathDown(netSide, nowMs()));
    }
    if (!anySideOpen() && m_started) {
        m_started = false;
        emit transportDisconnected();
    }
    flushQueued();
    checkLinkState();
}

}  // namespace front
}  // namespace arp
