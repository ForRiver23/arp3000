#ifndef ARP_PROTO_DEBUG_MONITOR_PUBLISHER_H
#define ARP_PROTO_DEBUG_MONITOR_PUBLISHER_H

#include "arp/proto_debug/export.h"

#include "arp/proto_debug/monitor_types.h"

#include <QList>
#include <QMap>
#include <QObject>
#include <QString>

class QLocalServer;
class QLocalSocket;

namespace arp {
namespace proto_debug {

// 报文监视通道的发布方（前置进程一侧）：在本地套接字上监听，每条记录推给所有订阅方。
// 订阅方读得慢、积压超过上限时，这一路暂时丢记录，不拖慢规约收发。
// 端口状态另记一份（每个端口最新的一条）：订阅方连上时先发全部端口的状态，之后有变化再推。
class ARP_PROTO_DEBUG_EXPORT MonitorPublisher : public QObject {
    Q_OBJECT

public:
    explicit MonitorPublisher(QObject* parent = nullptr);
    ~MonitorPublisher() override;

    // 上次异常退出留下的同名套接字会先清掉再监听。
    bool listen(const QString& channelName, QString* error);
    void close();
    bool isListening() const;
    QString channelName() const;

    // 没有订阅方时 publish 什么也不做；调用方可以先看它，省掉拼记录。
    int clientCount() const;
    // 至少存在一个未达积压上限的订阅方时返回真；无订阅方或全部订阅方均积压超限时省掉拼记录与解析。
    bool hasWritableSubscriber() const;
    void publish(const DebugRecord& record);
    // 记下一个端口的最新状态并推给已连上的订阅方（没有订阅方也记，连上时补发）。
    void publishPortStatus(const PortStatus& status);
    QList<PortStatus> portStatuses() const;

private slots:
    void onNewConnection();

private:
    void send(const QByteArray& frame, bool always);

    QLocalServer* m_server;
    QList<QLocalSocket*> m_clients;
    QMap<qint64, PortStatus> m_ports;
};

}  // namespace proto_debug
}  // namespace arp

#endif
