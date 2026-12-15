#include "arp/soundplay/sound_channel.h"

#include <QLocalSocket>

namespace arp {
namespace soundplay {

namespace {

const int kReconnectIntervalMs = 1500;

}  // namespace

SoundChannel::SoundChannel(QObject *parent)
    : QObject(parent),
      m_socket(new QLocalSocket(this)),
      m_needResync(false),
      m_haveMute(false),
      m_muted(false),
      m_haveVolume(false),
      m_volume(100),
      m_activeContinuous(false) {
    m_reconnectTimer.setSingleShot(true);
    m_reconnectTimer.setInterval(kReconnectIntervalMs);
    connect(&m_reconnectTimer, &QTimer::timeout, this, [this]() {
        if (m_socket->state() == QLocalSocket::UnconnectedState &&
            (m_activeContinuous || !m_queue.isEmpty())) {
            m_socket->connectToServer(serverName());
        }
    });
    connect(m_socket, &QLocalSocket::connected, this, [this]() {
        m_reconnectTimer.stop();
        m_error.clear();
        if (m_needResync) {
            QByteArray resync;
            if (m_haveMute) {
                resync.append(SoundCommand::mute(m_muted).encode());
            }
            if (m_haveVolume) {
                resync.append(SoundCommand::volume(m_volume).encode());
            }
            if (m_activeContinuous && !m_muted) {
                resync.append(m_continuousPlay.encode());
            }
            m_queue.prepend(resync);
            m_needResync = false;
        }
        flush();
        emit connectedChanged(true);
    });
    connect(m_socket, &QLocalSocket::disconnected, this, [this]() {
        m_needResync = true;
        scheduleReconnect();
        emit connectedChanged(false);
    });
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
        m_needResync = true;
        scheduleReconnect();
    });
}

void SoundChannel::setInstance(const QString &instance) {
    if (m_instance == instance) {
        return;
    }
    m_instance = instance;
    m_reconnectTimer.stop();
    m_socket->abort();
    m_needResync = m_haveMute || m_haveVolume || m_activeContinuous;
    scheduleReconnect();
}

QString SoundChannel::serverName() const { return soundSocketName(m_instance); }

void SoundChannel::noteCommandState(const SoundCommand &command) {
    switch (command.kind) {
        case SoundCommand::Mute:
            m_haveMute = true;
            m_muted = command.muted;
            if (m_muted) {
                m_activeContinuous = false;
            }
            break;
        case SoundCommand::Volume:
            m_haveVolume = true;
            m_volume = command.volumePercent;
            break;
        case SoundCommand::Play:
            if (command.repeat == 0 && !m_muted) {
                m_activeContinuous = true;
                m_continuousPlay = command;
            } else {
                m_activeContinuous = false;
            }
            break;
        case SoundCommand::Stop:
            m_activeContinuous = false;
            break;
        case SoundCommand::Ping:
        case SoundCommand::Invalid:
            break;
    }
}

void SoundChannel::scheduleReconnect() {
    if (m_activeContinuous && !m_muted && !m_reconnectTimer.isActive() &&
        m_socket->state() != QLocalSocket::ConnectedState) {
        m_reconnectTimer.start();
    }
}

void SoundChannel::send(const SoundCommand &command) {
    noteCommandState(command);
    if (!m_activeContinuous) {
        m_reconnectTimer.stop();
    }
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
