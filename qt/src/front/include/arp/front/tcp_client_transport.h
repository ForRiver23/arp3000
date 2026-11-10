#ifndef ARP_FRONT_TCP_CLIENT_TRANSPORT_H
#define ARP_FRONT_TCP_CLIENT_TRANSPORT_H

#include "arp/front/byte_transport.h"

#include <QtCore/QString>
#include <QtCore/QTimer>

class QTcpSocket;

namespace arp {
namespace protocol {
struct NetLink;
}

namespace front {

// TCP 客户端传输（IEC 104 主站、Modbus TCP 主站用）。
// open() 之后保持连接意图：断开或连接失败后，每隔重连间隔重连一次，直到 close()。
class TcpClientTransport : public ByteTransport {
    Q_OBJECT
public:
    static const int kDefaultReconnectMs = 5000;

    explicit TcpClientTransport(QObject* parent = nullptr);
    virtual ~TcpClientTransport();

    // 地址与端口由调用方给。取自 CFGCOMMPORT 时用 setEndpointFromNetLink：
    // 地址对应 PARANETADDR（或 PARANETADDRB），端口对应 PARANETPORT。
    // 连接已经在进行中时修改端点，下一次 open 才生效。
    void setEndpoint(const QString& address, int port);
    void setEndpointFromNetLink(const protocol::NetLink& link);
    QString address() const;
    int port() const;

    // 重连间隔（毫秒）。小于等于 0 表示断开后不自动重连。
    void setReconnectIntervalMs(int ms);
    int reconnectIntervalMs() const;

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray& bytes) override;

private slots:
    void onConnected();
    void onDisconnected();
    void onReadyRead();
    void onSocketError();
    void onReconnectTimer();

private:
    void connectNow();
    void scheduleReconnect();

    QTcpSocket* m_socket;
    QTimer m_reconnectTimer;
    QString m_address;
    int m_port;
    int m_reconnectMs;
    bool m_wanted;
    bool m_opened;
};

}  // namespace front
}  // namespace arp

#endif
