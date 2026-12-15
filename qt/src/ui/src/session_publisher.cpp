#include "arp/ui/session_publisher.h"

#include "arp/ui/session_channel.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QLocalServer>
#include <QLocalSocket>

namespace arp {
namespace ui {

namespace {

/* 探活的等待时长：本机套接字，活着的发布方几毫秒就能连上。 */
const int kProbeTimeoutMs = 150;

/* 同名通道上已有活着的发布方（另一个任务栏实例）。 */
bool liveServerOn(const QString &name)
{
    QLocalSocket probe;
    probe.connectToServer(name);
    const bool alive =
        probe.state() == QLocalSocket::ConnectedState || probe.waitForConnected(kProbeTimeoutMs);
    if (alive) {
        probe.disconnectFromServer();
    }
    return alive;
}

} // namespace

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
    if (m_server->isListening() && m_server->serverName() == m_channel) {
        return true;
    }
    // 先探活：已有存活的发布方时不能删它的通道文件（Linux），也不能在同名管道上双监听（Windows），
    // 否则订阅方会被劫到新实例上。
    if (liveServerOn(m_channel)) {
        if (error != nullptr) {
            *error = QCoreApplication::translate("arp::ui::SessionPublisher",
                                                 "登录共享通道 %1 已被运行中的实例占用")
                         .arg(m_channel);
        }
        return false;
    }
    if (m_server->listen(m_channel)) {
        return true;
    }
    /* 没有活着的发布方：上次异常退出可能留下了通道文件，删掉再试一次。 */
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
