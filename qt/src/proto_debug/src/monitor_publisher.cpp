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

bool MonitorPublisher::hasWritableSubscriber() const {
    for (int i = 0; i < m_clients.size(); ++i) {
        if (m_clients.at(i)->bytesToWrite() <= kMaxBacklogBytes) {
            return true;
        }
    }
    return false;
}

void MonitorPublisher::publish(const DebugRecord& record) {
    if (m_clients.isEmpty()) {
        return;
    }
    const QByteArray frame = frameRecord(record);
    if (frame.size() - 4 > kMaxWireRecordBytes) {
        return;
    }
    send(frame, false);
}

void MonitorPublisher::publishPortStatus(const PortStatus& status) {
    m_ports.insert(status.portId, status);
    send(framePortStatus(status), true);
}

QList<PortStatus> MonitorPublisher::portStatuses() const {
    return m_ports.values();
}

// 报文在积压超过上限时丢掉；端口状态很少、又不能丢（丢了界面就一直是旧状态），总是写。
void MonitorPublisher::send(const QByteArray& frame, bool always) {
    for (int i = 0; i < m_clients.size(); ++i) {
        QLocalSocket* client = m_clients.at(i);
        if (!always && client->bytesToWrite() > kMaxBacklogBytes) {
            continue;
        }
        client->write(frame);
    }
}

void MonitorPublisher::onNewConnection() {
    while (m_server->hasPendingConnections()) {
        QLocalSocket* client = m_server->nextPendingConnection();
        m_clients.append(client);
        // 先发全部端口的状态：订阅方中途连上也知道哪些端口通、断了多久。
        for (QMap<qint64, PortStatus>::const_iterator it = m_ports.constBegin();
             it != m_ports.constEnd(); ++it) {
            client->write(framePortStatus(it.value()));
        }
        connect(client, &QLocalSocket::disconnected, this, [this, client]() {
            m_clients.removeAll(client);
            client->deleteLater();
        });
    }
}

}  // namespace proto_debug
}  // namespace arp
