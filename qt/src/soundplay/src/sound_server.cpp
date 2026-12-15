#include "arp/soundplay/sound_server.h"

#include "arp/soundplay/sound_command.h"
#include "arp/soundplay/sound_player.h"

#include <QLocalServer>
#include <QLocalSocket>

namespace arp {
namespace soundplay {

namespace {

const int kMaxSoundClients = 32;
const qint64 kMaxSoundLineBytes = 8192;
const int kProbeTimeoutMs = 150;

bool liveServerOn(const QString &name) {
    QLocalSocket probe;
    probe.connectToServer(name);
    const bool alive =
        probe.state() == QLocalSocket::ConnectedState || probe.waitForConnected(kProbeTimeoutMs);
    if (alive) {
        probe.disconnectFromServer();
    }
    return alive;
}

}  // namespace

SoundServer::SoundServer(SoundPlayer *player, QObject *parent)
    : QObject(parent), m_player(player), m_server(new QLocalServer(this)), m_clientCount(0) {
    connect(m_server, &QLocalServer::newConnection, this, [this]() { onConnection(); });
}

bool SoundServer::listen(const QString &instance, QString *error) {
    const QString name = soundSocketName(instance);
    if (m_server->isListening() && m_server->serverName() == name) {
        return true;
    }
    if (liveServerOn(name)) {
        if (error != nullptr) {
            *error = QStringLiteral("声音服务通道 %1 已被运行中的实例占用").arg(name);
        }
        return false;
    }
    if (m_server->listen(name)) {
        return true;
    }
    QLocalServer::removeServer(name);
    if (!m_server->listen(name)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法监听 %1：%2").arg(name, m_server->errorString());
        }
        return false;
    }
    return true;
}

QString SoundServer::serverName() const { return m_server->serverName(); }

void SoundServer::onConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        if (m_clientCount >= kMaxSoundClients) {
            socket->abort();
            socket->deleteLater();
            continue;
        }
        ++m_clientCount;
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { onReadable(socket); });
        connect(socket, &QLocalSocket::disconnected, this, [this, socket]() {
            if (m_clientCount > 0) {
                --m_clientCount;
            }
            socket->deleteLater();
        });
        onReadable(socket);
    }
}

void SoundServer::onReadable(QLocalSocket *socket) {
    while (socket->canReadLine()) {
        const QByteArray line = socket->readLine(kMaxSoundLineBytes + 1);
        if (line.size() > kMaxSoundLineBytes && !line.endsWith('\n')) {
            socket->abort();
            return;
        }
        const SoundCommand command = SoundCommand::decode(line);
        if (command.kind == SoundCommand::Ping) {
            socket->write("pong\n");
            continue;
        }
        m_player->execute(command);
    }
    if (socket->bytesAvailable() > kMaxSoundLineBytes) {
        socket->abort();
    }
}

}  // namespace soundplay
}  // namespace arp
