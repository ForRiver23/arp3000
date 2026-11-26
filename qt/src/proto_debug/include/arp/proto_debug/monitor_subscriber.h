#ifndef ARP_PROTO_DEBUG_MONITOR_SUBSCRIBER_H
#define ARP_PROTO_DEBUG_MONITOR_SUBSCRIBER_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/monitor_types.h"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

class QLocalSocket;

namespace arp {
namespace proto_debug {

// 报文监视通道的订阅方（报文监视页一侧）：连上发布方后收记录和端口状态。
// 发布方没起来或退出时每秒重连一次；收到的字节对不上线格式时断开重连。
// 端口状态按端口记最新的一份；与发布方断开后各端口的通断改为不知道（计数保留）。
class ARP_PROTO_DEBUG_EXPORT MonitorSubscriber : public QObject {
    Q_OBJECT

public:
    static const int kRetryIntervalMs = 1000;

    explicit MonitorSubscriber(QObject* parent = nullptr);

    void start(const QString& channelName);
    void stop();
    QString channelName() const;
    bool isConnected() const;
    // 一个端口最新的状态；没收到过时返回假。
    bool portStatus(qint64 portId, PortStatus* status) const;
    QList<PortStatus> portStatuses() const;

signals:
    // 一次读到的全部完整记录，按到达顺序。
    void recordsReceived(const QVector<arp::proto_debug::DebugRecord>& records);
    void connectedChanged(bool connected);
    // 一次读到的端口状态（连上时是全部端口的，之后是变了的），以及断开时改为不知道的各端口。
    void portStatusReceived(const QVector<arp::proto_debug::PortStatus>& statuses);

private slots:
    void tryConnect();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onSocketError();

private:
    void setConnected(bool connected);
    void scheduleRetry();
    void forgetLinks();

    QLocalSocket* m_socket;
    QTimer m_retry;
    QByteArray m_pending;
    QHash<qint64, PortStatus> m_ports;
    QString m_channel;
    bool m_started;
    bool m_connected;
};

}  // namespace proto_debug
}  // namespace arp

#endif
