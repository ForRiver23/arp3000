#include "arp/soundplay/sound_channel.h"

#include <QLocalSocket>

namespace arp {
namespace soundplay {

SoundChannel::SoundChannel(QObject *parent) : QObject(parent), m_socket(new QLocalSocket(this)) {
    connect(m_socket, &QLocalSocket::connected, this, [this]() {
        m_error.clear();
        flush();
        emit connectedChanged(true);
    });
    connect(m_socket, &QLocalSocket::disconnected, this,
            [this]() { emit connectedChanged(false); });
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
#else
    connect(
        m_socket,
        static_cast<void (QLocalSocket::*)(QLocalSocket::LocalSocketError)>(&QLocalSocket::error),
        this, [this](QLocalSocket::LocalSocketError) {
#endif
        m_error = m_socket->errorString();
        m_queue.clear();
    });
}

void SoundChannel::setInstance(const QString &instance) {
    if (m_instance == instance) {
        return;
    }
    m_instance = instance;
    m_socket->abort();
}

QString SoundChannel::serverName() const { return soundSocketName(m_instance); }

void SoundChannel::send(const SoundCommand &command) {
    m_queue.append(command.encode());
    if (m_socket->state() == QLocalSocket::ConnectedState) {
        flush();
        return;
    }
    if (m_socket->state() == QLocalSocket::UnconnectedState) {
        m_socket->connectToServer(serverName());
    }
}

bool SoundChannel::isConnected() const { return m_socket->state() == QLocalSocket::ConnectedState; }

QString SoundChannel::lastError() const { return m_error; }

void SoundChannel::flush() {
    if (!m_queue.isEmpty()) {
        m_socket->write(m_queue);
        m_socket->flush();
        m_queue.clear();
    }
}

}  // namespace soundplay
}  // namespace arp
