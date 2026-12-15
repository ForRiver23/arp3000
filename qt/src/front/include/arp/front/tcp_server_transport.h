#ifndef ARP_FRONT_TCP_SERVER_TRANSPORT_H
#define ARP_FRONT_TCP_SERVER_TRANSPORT_H

#include "arp/front/export.h"

#include "arp/front/byte_transport.h"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtCore/QTimer>

class QTcpServer;
class QTcpSocket;

namespace arp {
namespace front {

// TCP 服务端传输（经正向隔离装置的接收方用：隔离装置只许高安全区一侧发起连接，低安全区一侧只能监听）。
// open() 开始监听；同一时间只用一个连接，新连接来了替换旧连接（先发 disconnected 再发 opened，
// 让上层会话清空旧连接的半帧缓冲），唯一的连接断开时发 disconnected，照常监听等下一次连接。
// 监听端口为 0 时由系统选，第一次监听后记住实际端口，之后重新监听仍用它。
// 若设了允许对端地址（setAllowedPeers），非白名单来源的新连接会被直接拒绝，不会踢掉现有连接。
class ARP_FRONT_TRANSPORT_EXPORT TcpServerTransport : public ByteTransport {
    Q_OBJECT
public:
    explicit TcpServerTransport(QObject* parent = nullptr);
    virtual ~TcpServerTransport();

    // 监听端口，对应 CFGCOMMPORT.PARANETPORT。
    void setListenPort(int port);
    // 监听的本地地址；空串表示 QHostAddress::Any。
    void setBindAddress(const QString& address);
    // 允许接入的对端 IP 白名单；为空时不限制（兼容原有自检与缺省配置）。
    void setAllowedPeers(const QStringList& addresses);
    // 入站连接静默超时（毫秒，<=0 不启用）：超时未收到任何字节时主动断开半开死连接。
    void setIdleTimeoutMs(int ms);
    int idleTimeoutMs() const;
    // 实际监听的端口；没在监听时为 0。
    quint16 listenPort() const;

    void open() override;
    void close() override;
    bool isOpen() const override;
    qint64 write(const QByteArray& bytes) override;

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();
    void onIdleTimeout();

private:
    bool peerAllowed(const QTcpSocket* socket) const;
    void armIdleTimer();
    void dropSocket();

    QTcpServer* m_server;
    QTcpSocket* m_socket;
    int m_port;
    QString m_bindAddress;
    QStringList m_allowedPeers;
    QTimer m_idleTimer;
    int m_idleTimeoutMs;
};

}  // namespace front
}  // namespace arp

#endif
