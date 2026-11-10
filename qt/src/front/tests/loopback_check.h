#ifndef ARP_FRONT_LOOPBACK_CHECK_H
#define ARP_FRONT_LOOPBACK_CHECK_H

#include "arp/protocol/iec104_session.h"

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QVector>

namespace arp {
namespace protocol {
class ModbusTcpSession;
struct ModbusMessage;
}

namespace front {

class PeerServer;
class TcpClientTransport;
class Iec104FrontDriver;
class ModbusTcpFrontDriver;

// 回环自检的流程控制。依次跑 IEC 104 阶段和 Modbus TCP 阶段，任何一步不符合即失败。
// 全部通过时 QCoreApplication 以 0 退出，失败以 1 退出。
class LoopbackCheck : public QObject {
    Q_OBJECT
public:
    explicit LoopbackCheck(QObject* parent = nullptr);
    virtual ~LoopbackCheck();

    // 监听、配置两条链路并启动 IEC 104 阶段。失败时返回 false，原因已经打印。
    bool start();

private slots:
    void onTimeout();
    void onIecLinkChanged(int state);
    void onIecApdu(const arp::protocol::Iec104Apdu& apdu);
    void onIecVerify();
    void onModbusOpened();
    void onModbusMessage(const arp::protocol::ModbusMessage& message);
    void onModbusNext();
    void onAllDone();
    void onSessionError(int error);
    void onTransportError(int netSide, const QString& text);

private:
    enum class Stage {
        IecWaitEnd,
        IecVerify,
        ModbusHolding,
        ModbusInput,
        Done,
        Failed
    };

    void configureLinks();
    void fail(const QString& reason);
    bool verifyIec104();
    bool checkGiConfirm();
    bool checkDigitalPoint();
    bool checkAnalogPoint();
    bool checkGiEnd();
    bool sendHoldingRead();
    bool sendInputRead();
    bool checkHoldingRegisters(const protocol::ModbusMessage& message);
    bool checkInputRegister(const protocol::ModbusMessage& message);

    PeerServer* m_iecPeer;
    PeerServer* m_modbusPeer;
    protocol::Iec104Session* m_iecSession;
    protocol::ModbusTcpSession* m_modbusSession;
    TcpClientTransport* m_iecTransport;
    TcpClientTransport* m_modbusTransport;
    Iec104FrontDriver* m_iecDriver;
    ModbusTcpFrontDriver* m_modbusDriver;
    QTimer m_timeout;
    Stage m_stage;
    bool m_giSent;
    QVector<protocol::Iec104Apdu> m_iecApdus;
};

}  // namespace front
}  // namespace arp

#endif
