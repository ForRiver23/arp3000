#include "arp/soundplay/sound_server.h"

#include "arp/soundplay/sound_command.h"
#include "arp/soundplay/sound_player.h"

#include <QLocalServer>
#include <QLocalSocket>

namespace arp {
namespace soundplay {

SoundServer::SoundServer(SoundPlayer *player, QObject *parent)
    : QObject(parent), m_player(player), m_server(new QLocalServer(this)) {
    connect(m_server, &QLocalServer::newConnection, this, [this]() { onConnection(); });
}

bool SoundServer::listen(const QString &instance, QString *error) {
    const QString name = soundSocketName(instance);
    QLocalServer::removeServer(name);
    if (!m_server->listen(name)) {
        *error = QStringLiteral("无法监听 %1：%2").arg(name, m_server->errorString());
        return false;
    }
    return true;
}

QString SoundServer::serverName() const { return m_server->serverName(); }

void SoundServer::onConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket *socket = m_server->nextPendingConnection();
        connect(socket, &QLocalSocket::readyRead, this, [this, socket]() { onReadable(socket); });
        connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        onReadable(socket);
    }
}

void SoundServer::onReadable(QLocalSocket *socket) {
    while (socket->canReadLine()) {
        const QByteArray line = socket->readLine();
        const SoundCommand command = SoundCommand::decode(line);
        if (command.kind == SoundCommand::Ping) {
            socket->write("pong\n");
            continue;
        }
        m_player->execute(command);
    }
}

}  // namespace soundplay
}  // namespace arp
