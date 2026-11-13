#ifndef ARP_PROTO_DEBUG_MONITOR_SUBSCRIBER_H
#define ARP_PROTO_DEBUG_MONITOR_SUBSCRIBER_H

#include "arp/proto_debug/monitor_types.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

class QLocalSocket;

namespace arp {
namespace proto_debug {

// 报文监视通道的订阅方（报文监视页一侧）：连上发布方后收记录。
// 发布方没起来或退出时每秒重连一次；收到的字节对不上线格式时断开重连。
class MonitorSubscriber : public QObject {
    Q_OBJECT

public:
    static const int kRetryIntervalMs = 1000;

    explicit MonitorSubscriber(QObject* parent = nullptr);

    void start(const QString& channelName);
    void stop();
    QString channelName() const;
    bool isConnected() const;

signals:
    // 一次读到的全部完整记录，按到达顺序。
    void recordsReceived(const QVector<arp::proto_debug::DebugRecord>& records);
    void connectedChanged(bool connected);

private slots:
    void tryConnect();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onSocketError();

private:
    void setConnected(bool connected);
    void scheduleRetry();

    QLocalSocket* m_socket;
    QTimer m_retry;
    QByteArray m_pending;
    QString m_channel;
    bool m_started;
    bool m_connected;
};

}  // namespace proto_debug
}  // namespace arp

#endif
