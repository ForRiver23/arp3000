#include "arp/proto_debug/monitor_subscriber.h"

#include "arp/proto_debug/monitor_channel.h"

#include <QLocalSocket>
#include <QtEndian>

namespace arp {
namespace proto_debug {

MonitorSubscriber::MonitorSubscriber(QObject* parent)
    : QObject(parent),
      m_socket(new QLocalSocket(this)),
      m_retry(),
      m_pending(),
      m_channel(),
      m_started(false),
      m_connected(false) {
    m_retry.setSingleShot(true);
    m_retry.setInterval(kRetryIntervalMs);
    connect(&m_retry, &QTimer::timeout, this, &MonitorSubscriber::tryConnect);
    connect(m_socket, &QLocalSocket::connected, this, &MonitorSubscriber::onConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &MonitorSubscriber::onReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &MonitorSubscriber::onDisconnected);
    connect(m_socket, SIGNAL(error(QLocalSocket::LocalSocketError)), this, SLOT(onSocketError()));
}

void MonitorSubscriber::start(const QString& channelName) {
    m_channel = channelName;
    m_started = true;
    tryConnect();
}

void MonitorSubscriber::stop() {
    m_started = false;
    m_retry.stop();
    m_socket->abort();
    m_pending.clear();
    forgetLinks();
    setConnected(false);
}

bool MonitorSubscriber::portStatus(qint64 portId, PortStatus* status) const {
    const QHash<qint64, PortStatus>::const_iterator it = m_ports.constFind(portId);
    if (it == m_ports.constEnd()) {
        return false;
    }
    *status = it.value();
    return true;
}

QList<PortStatus> MonitorSubscriber::portStatuses() const {
    return m_ports.values();
}

// 发布方不在了：各端口的通断不再可信，改为不知道；收发计数是发布方启动以来的，留着。
void MonitorSubscriber::forgetLinks() {
    QVector<PortStatus> changed;
    for (QHash<qint64, PortStatus>::iterator it = m_ports.begin(); it != m_ports.end(); ++it) {
        if (it.value().link == kPortLinkUnknown) {
            continue;
        }
        it.value().link = kPortLinkUnknown;
        it.value().downSince = QDateTime();
        changed.append(it.value());
    }
    if (!changed.isEmpty()) {
        emit portStatusReceived(changed);
    }
}

QString MonitorSubscriber::channelName() const {
    return m_channel;
}

bool MonitorSubscriber::isConnected() const {
    return m_connected;
}

void MonitorSubscriber::tryConnect() {
    if (!m_started) {
        return;
    }
    if (m_socket->state() == QLocalSocket::UnconnectedState) {
        m_socket->connectToServer(m_channel);
    }
}

void MonitorSubscriber::onConnected() {
    m_pending.clear();
    setConnected(true);
}

void MonitorSubscriber::onReadyRead() {
    m_pending.append(m_socket->readAll());
    QVector<DebugRecord> records;
    QVector<PortStatus> ports;
    bool broken = false;
    const int size = m_pending.size();
    int offset = 0;
    while (size - offset >= 4) {
        const quint32 length = qFromBigEndian<quint32>(
            reinterpret_cast<const uchar*>(m_pending.constData() + offset));
        if (length > static_cast<quint32>(kMaxWireRecordBytes)) {
            broken = true;
            break;
        }
        const int total = 4 + static_cast<int>(length);
        if (size - offset < total) {
            break;
        }
        const QByteArray payload = m_pending.mid(offset + 4, static_cast<int>(length));
        DebugRecord record;
        PortStatus port;
        if (decodeRecord(payload, &record)) {
            records.append(record);
        } else if (decodePortStatus(payload, &port)) {
            m_ports.insert(port.portId, port);
            ports.append(port);
        }
        offset += total;
    }
    if (offset >= size) {
        m_pending.clear();
    } else if (offset > 0) {
        m_pending.remove(0, offset);
    }
    if (!ports.isEmpty()) {
        emit portStatusReceived(ports);
    }
    if (!records.isEmpty()) {
        emit recordsReceived(records);
    }
    if (broken) {
        // 长度头对不上，后面的字节都无法分界，断开后重连从头开始。
        m_socket->abort();
    }
}

void MonitorSubscriber::onDisconnected() {
    m_pending.clear();
    forgetLinks();
    setConnected(false);
    scheduleRetry();
}

void MonitorSubscriber::onSocketError() {
    // 连不上时 Qt 先发错误信号、之后才把状态改成未连接，这里不能按状态决定是否重连，
    // 否则发布方晚于订阅方起来（前置进程后起）时第一次失败后就再也不连。重连定时器到点时
    // tryConnect 只在未连接状态下才真正去连。
    if (m_socket->state() != QLocalSocket::ConnectedState) {
        setConnected(false);
    }
    scheduleRetry();
}

void MonitorSubscriber::setConnected(bool connected) {
    if (m_connected == connected) {
        return;
    }
    m_connected = connected;
    emit connectedChanged(connected);
}

void MonitorSubscriber::scheduleRetry() {
    if (m_started && !m_retry.isActive()) {
        m_retry.start();
    }
}

}  // namespace proto_debug
}  // namespace arp
