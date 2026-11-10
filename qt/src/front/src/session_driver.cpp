#include "arp/front/session_driver.h"

#include "arp/protocol/session.h"

#include <QtCore/QDateTime>

namespace arp {
namespace front {

SessionDriver::SessionDriver(protocol::Session* session, ByteTransport* transport, QObject* parent)
    : QObject(parent)
    , m_session(session)
    , m_transport(transport)
    , m_tickTimer()
    , m_tickMs(kDefaultTickMs)
    , m_running(false)
    , m_transportUp(false)
    , m_lastState(protocol::LinkStateDown)
{
    m_tickTimer.setInterval(m_tickMs);
    connect(&m_tickTimer, SIGNAL(timeout()), this, SLOT(onTick()));
    connect(m_transport, SIGNAL(bytesReceived(QByteArray)), this, SLOT(onBytes(QByteArray)));
    connect(m_transport, SIGNAL(opened()), this, SLOT(onTransportOpened()));
    connect(m_transport, SIGNAL(disconnected()), this, SLOT(onTransportDisconnected()));
    connect(m_transport, SIGNAL(errorOccurred(QString)), this, SLOT(onTransportError(QString)));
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
    m_transport->open();
}

void SessionDriver::stop()
{
    m_running = false;
    m_tickTimer.stop();
    m_transport->close();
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

ByteTransport* SessionDriver::transport() const
{
    return m_transport;
}

int SessionDriver::linkState() const
{
    return m_lastState;
}

void SessionDriver::takeQueued(QVector<QByteArray>* frames)
{
    if (frames != nullptr) {
        frames->clear();
    }
}

void SessionDriver::afterFeed()
{
}

void SessionDriver::onOpened()
{
}

bool SessionDriver::writeFrame(const QByteArray& frame)
{
    return m_transport->write(frame) >= 0;
}

bool SessionDriver::writeFrames(const QVector<QByteArray>& frames)
{
    bool all = true;
    for (int i = 0; i < frames.size(); ++i) {
        if (!writeFrame(frames.at(i))) {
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
    return writeFrame(frame);
}

void SessionDriver::flushQueued()
{
    QVector<QByteArray> frames;
    takeQueued(&frames);
    if (!frames.isEmpty()) {
        writeFrames(frames);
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
    return QDateTime::currentMSecsSinceEpoch();
}

int SessionDriver::effectiveState() const
{
    // 传输没有连上时，会话里残留的状态不再有效。
    if (!m_transportUp) {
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

void SessionDriver::onTick()
{
    const protocol::SessionTick tick = m_session->onTick(nowMs());
    writeFrames(tick.sendFrames);
    if (!tick.yxWrites.isEmpty()) {
        emit yxWritesReady(tick.yxWrites);
    }
    reportSessionError(tick.error);
    flushQueued();
    checkLinkState();
}

void SessionDriver::onBytes(const QByteArray& bytes)
{
    reportSessionError(feedSession(bytes, nowMs()));
    afterFeed();
    flushQueued();
    checkLinkState();
}

void SessionDriver::onTransportOpened()
{
    m_transportUp = true;
    onOpened();
    checkLinkState();
    emit transportOpened();
}

void SessionDriver::onTransportDisconnected()
{
    m_transportUp = false;
    checkLinkState();
    emit transportDisconnected();
}

void SessionDriver::onTransportError(const QString& text)
{
    emit transportError(text);
}

}  // namespace front
}  // namespace arp
