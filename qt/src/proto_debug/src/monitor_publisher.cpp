#include "arp/proto_debug/monitor_publisher.h"

#include "arp/proto_debug/monitor_channel.h"

#include <QLocalServer>
#include <QLocalSocket>

namespace arp {
namespace proto_debug {
namespace {

// 一个订阅方未读走的字节上限。报文监视页卡住时前置进程的内存不跟着涨。
const qint64 kMaxBacklogBytes = 4 * 1024 * 1024;

}  // namespace

MonitorPublisher::MonitorPublisher(QObject* parent)
    : QObject(parent), m_server(new QLocalServer(this)), m_clients() {
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &MonitorPublisher::onNewConnection);
}

MonitorPublisher::~MonitorPublisher() {
    close();
}

bool MonitorPublisher::listen(const QString& channelName, QString* error) {
    if (m_server->listen(channelName)) {
        return true;
    }
    QLocalServer::removeServer(channelName);
    if (m_server->listen(channelName)) {
        return true;
    }
    if (error != nullptr) {
        *error = m_server->errorString();
    }
    return false;
}

void MonitorPublisher::close() {
    m_server->close();
    // 断开回调会改 m_clients，先取副本再逐个断开。
    const QList<QLocalSocket*> clients = m_clients;
    m_clients.clear();
    for (int i = 0; i < clients.size(); ++i) {
        clients.at(i)->disconnectFromServer();
        clients.at(i)->deleteLater();
    }
}

bool MonitorPublisher::isListening() const {
    return m_server->isListening();
}

QString MonitorPublisher::channelName() const {
    return m_server->serverName();
}

int MonitorPublisher::clientCount() const {
    return m_clients.size();
}

void MonitorPublisher::publish(const DebugRecord& record) {
    if (m_clients.isEmpty()) {
        return;
    }
    const QByteArray frame = frameRecord(record);
    if (frame.size() - 4 > kMaxWireRecordBytes) {
        return;
    }
    for (int i = 0; i < m_clients.size(); ++i) {
        QLocalSocket* client = m_clients.at(i);
        if (client->bytesToWrite() > kMaxBacklogBytes) {
            continue;
        }
        client->write(frame);
    }
}

void MonitorPublisher::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket* client = m_server->nextPendingConnection();
        m_clients.append(client);
        connect(client, &QLocalSocket::disconnected, this, [this, client]() {
            m_clients.removeAll(client);
            client->deleteLater();
        });
    }
}

}  // namespace proto_debug
}  // namespace arp
