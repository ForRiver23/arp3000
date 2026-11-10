#include "arp/ui/session_subscriber.h"

#include "arp/ui/session_channel.h"

#include <QLocalSocket>

namespace arp {
namespace ui {

namespace {

const int kRetryIntervalMs = 200;

}

SessionSubscriber::SessionSubscriber(QObject *parent)
    : QObject(parent),
      m_socket(new QLocalSocket(this)),
      m_expectState(false),
      m_started(false)
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryIntervalMs);
    connect(&m_retry, &QTimer::timeout, this, &SessionSubscriber::tryConnect);
    connect(m_socket, &QLocalSocket::connected, this, &SessionSubscriber::onConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &SessionSubscriber::onReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &SessionSubscriber::onDisconnected);
    connect(m_socket, SIGNAL(error(QLocalSocket::LocalSocketError)), this, SLOT(onSocketError()));
}

void SessionSubscriber::setChannelName(const QString &channelName)
{
    m_channel = channelName.isEmpty() ? defaultSessionChannelName() : channelName;
}

QString SessionSubscriber::channelName() const
{
    return m_channel.isEmpty() ? defaultSessionChannelName() : m_channel;
}

void SessionSubscriber::start()
{
    m_started = true;
    tryConnect();
}

void SessionSubscriber::stop()
{
    m_started = false;
    m_retry.stop();
    m_socket->abort();
    applyLoggedOut();
}

const Session &SessionSubscriber::session() const
{
    return m_session;
}

bool SessionSubscriber::isConnected() const
{
    return m_socket->state() == QLocalSocket::ConnectedState;
}

void SessionSubscriber::tryConnect()
{
    if (!m_started) {
        return;
    }
    if (m_socket->state() == QLocalSocket::UnconnectedState) {
        m_socket->connectToServer(channelName());
    }
}

void SessionSubscriber::onConnected()
{
    m_pending.clear();
    m_expectState = false;
}

void SessionSubscriber::onReadyRead()
{
    m_pending.append(m_socket->readAll());
    while (true) {
        const int newline = m_pending.indexOf('\n');
        if (newline < 0) {
            break;
        }
        QString line = QString::fromUtf8(m_pending.left(newline));
        m_pending.remove(0, newline + 1);
        if (line.endsWith(QLatin1Char('\r'))) {
            line.chop(1);
        }
        handleLine(line);
    }
}

void SessionSubscriber::handleLine(const QString &line)
{
    if (line == QString::fromLatin1(kSessionHeader)) {
        m_expectState = true;
        return;
    }
    if (!m_expectState) {
        return;
    }
    m_expectState = false;
    Session next;
    if (decodeSessionState(line, &next)) {
        m_session = next;
        emitState();
    }
}

void SessionSubscriber::onDisconnected()
{
    m_pending.clear();
    m_expectState = false;
    applyLoggedOut();
    if (m_started) {
        m_retry.start();
    }
}

void SessionSubscriber::onSocketError()
{
    /* 没连上时只有 error 信号，没有 disconnected：这里也要安排重连。 */
    if (m_started && m_socket->state() == QLocalSocket::UnconnectedState) {
        m_retry.start();
    }
}

void SessionSubscriber::applyLoggedOut()
{
    if (m_session.isLoggedIn()) {
        m_session.end();
        emitState();
    }
}

void SessionSubscriber::emitState()
{
    emit sessionChanged(m_session.isLoggedIn(), m_session.userName(), roleRank(m_session.role()));
}

} // namespace ui
} // namespace arp
