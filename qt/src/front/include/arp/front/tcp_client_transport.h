#ifndef ARP_FRONT_TCP_CLIENT_TRANSPORT_H
#define ARP_FRONT_TCP_CLIENT_TRANSPORT_H

#include "arp/front/export.h"

#include <QtCore/QString>
#include <QtCore/QTimer>

#include "arp/front/byte_transport.h"

class QTcpSocket;

namespace arp {
namespace protocol {
struct NetLink;
}

namespace front {

// TCP 客户端传输（IEC 104 主站、Modbus TCP 主站用）。
// open() 之后保持连接意图：断开或连接失败后，每隔重连间隔重连一次，直到 close()。
// 一次连接在连接超时（IEC 104 的 t0，缺省 30 秒）内没连上就放弃，按重连间隔再试，
// 不等操作系统几分钟的 SYN 超时。
class ARP_FRONT_TRANSPORT_EXPORT TcpClientTransport : public ByteTransport {
    Q_OBJECT
public:
    static const int kDefaultReconnectMs = 5000;
    static const int kDefaultConnectTimeoutMs = 30000;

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
    // 连接超时（毫秒）。小于等于 0 表示不限，由操作系统决定。
    void setConnectTimeoutMs(int ms);
    int connectTimeoutMs() const;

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
    void onConnectTimeout();

private:
    void connectNow();
    void scheduleReconnect();

    QTcpSocket* m_socket;
    QTimer m_reconnectTimer;
    QTimer m_connectTimer;
    QString m_address;
    int m_port;
    int m_reconnectMs;
    int m_connectTimeoutMs;
    bool m_wanted;
    bool m_opened;
};

}  // namespace front
}  // namespace arp

#endif
