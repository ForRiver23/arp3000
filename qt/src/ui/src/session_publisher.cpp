#include "arp/ui/session_publisher.h"

#include "arp/ui/session_channel.h"

#include <QByteArray>
#include <QLocalServer>
#include <QLocalSocket>

namespace arp {
namespace ui {

SessionPublisher::SessionPublisher(QObject *parent)
    : QObject(parent),
      m_server(new QLocalServer(this))
{
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &SessionPublisher::onNewConnection);
}

SessionPublisher::~SessionPublisher()
{
    close();
}

bool SessionPublisher::listen(const QString &channelName, QString *error)
{
    m_channel = channelName.isEmpty() ? defaultSessionChannelName() : channelName;
    if (m_server->listen(m_channel)) {
        return true;
    }
    /* 上次异常退出可能留下了通道文件，删掉再试一次。 */
    QLocalServer::removeServer(m_channel);
    if (m_server->listen(m_channel)) {
        return true;
    }
    if (error != nullptr) {
        *error = m_server->errorString();
    }
    return false;
}

QString SessionPublisher::channelName() const
{
    return m_channel;
}

void SessionPublisher::publish(const Session &session)
{
    m_session = session;
    for (int i = 0; i < m_clients.size(); ++i) {
        sendState(m_clients.at(i));
    }
}

void SessionPublisher::close()
{
    m_server->close();
    /* 断开回调会改 m_clients，先取副本再逐个断开。 */
    const QList<QLocalSocket *> clients = m_clients;
    m_clients.clear();
    for (int i = 0; i < clients.size(); ++i) {
        clients.at(i)->disconnectFromServer();
        clients.at(i)->deleteLater();
    }
}

int SessionPublisher::clientCount() const
{
    return m_clients.size();
}

void SessionPublisher::onNewConnection()
{
    while (m_server->hasPendingConnections()) {
        QLocalSocket *client = m_server->nextPendingConnection();
        m_clients.append(client);
        connect(client, &QLocalSocket::disconnected, this, [this, client]() {
            m_clients.removeAll(client);
            client->deleteLater();
        });
        sendState(client);
    }
}

void SessionPublisher::sendState(QLocalSocket *client) const
{
    const QByteArray payload = QString::fromLatin1(kSessionHeader).toUtf8() + "\n"
        + encodeSessionState(m_session).toUtf8() + "\n";
    client->write(payload);
    client->flush();
}

} // namespace ui
} // namespace arp
