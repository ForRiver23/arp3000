#ifndef ARP_FRONT_PEER_SERVER_H
#define ARP_FRONT_PEER_SERVER_H

#include <QtCore/QByteArray>
#include <QtCore/QObject>

class QTcpServer;
class QTcpSocket;

namespace arp {
namespace protocol {
namespace test {
class Iec104SimPeer;
class ModbusSimPeer;
}
}

namespace front {

// 仿真对端服务：一个 QTcpServer，监听回环地址的随机端口。
// 接入一个连接后，用 tests/sim_peer 的仿真对端应答；同一时间只接一个连接。
class PeerServer : public QObject {
    Q_OBJECT
public:
    enum class Kind {
        Iec104,
        ModbusTcp
    };

    PeerServer(Kind kind, QObject* parent = nullptr);
    virtual ~PeerServer();

    bool listen();
    quint16 port() const;

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();

private:
    void answerIec104(const QByteArray& bytes);
    void answerModbusTcp(const QByteArray& bytes);
    void deletePeer();

    Kind m_kind;
    QTcpServer* m_server;
    QTcpSocket* m_socket;
    protocol::test::Iec104SimPeer* m_iec104;
    protocol::test::ModbusSimPeer* m_modbusTcp;
    QByteArray m_rx;
};

}  // namespace front
}  // namespace arp

#endif
