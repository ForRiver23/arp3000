#ifndef ARP_FRONT_PEER_SERVER_H
#define ARP_FRONT_PEER_SERVER_H

#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QObject>
#include <QtCore/QVector>

class QTcpServer;
class QTcpSocket;

namespace arp {
namespace protocol {
namespace test {
class Iec104SimPeer;
class ModbusSimPeer;
}  // namespace test
}  // namespace protocol

namespace front {

// 仿真对端服务：一个 QTcpServer，监听回环地址的随机端口。
// 接入一个连接后，用 tests/sim_peer 的仿真对端应答；同一时间只接一个连接。
class PeerServer : public QObject {
    Q_OBJECT
public:
    enum class Kind { Iec104, ModbusTcp };

    PeerServer(Kind kind, QObject* parent = nullptr);
    virtual ~PeerServer();

    bool listen();
    quint16 port() const;
    // 关闭监听并断开当前连接。用于模拟一侧网络断开。
    void closeServer();
    // IEC 104 对端自发一条带时标的单点变位（COT 3）。没有连接或不是 IEC 104 时返回 false。
    bool sendSinglePointTime(quint32 pointId, bool on, const QDateTime& time);
    // 收到的字节数与发出的帧数，用来判断数据从哪一侧走。
    qint64 bytesReceived() const;
    // 静默时对端照常接收并处理报文，应答先压住不发（像装置卡住，TCP 里的数据并不丢），
    // 用于模拟超时；恢复时按序补发压住的帧，序号与对端保持一致。
    void setSilent(bool silent);
    int framesSent() const;

private slots:
    void onNewConnection();
    void onReadyRead();
    void onDisconnected();

private:
    void answerIec104(const QByteArray& bytes);
    void answerModbusTcp(const QByteArray& bytes);
    void deletePeer();
    void writeFrame(const QByteArray& frame);

    Kind m_kind;
    QTcpServer* m_server;
    QTcpSocket* m_socket;
    protocol::test::Iec104SimPeer* m_iec104;
    protocol::test::ModbusSimPeer* m_modbusTcp;
    QByteArray m_rx;
    qint64 m_bytesReceived;
    bool m_silent;
    QVector<QByteArray> m_held;
    int m_framesSent;
};

}  // namespace front
}  // namespace arp

#endif
