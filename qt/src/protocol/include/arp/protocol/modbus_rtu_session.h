#ifndef ARP_PROTOCOL_MODBUS_RTU_SESSION_H
#define ARP_PROTOCOL_MODBUS_RTU_SESSION_H

#include "arp/protocol/modbus_types.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

// Modbus RTU：地址、功能码、CRC16。串口参数来自 CFGCOMMPORT。
// RTU 没有事务号，应答只能按从站、功能码、长度对上请求，所以：
//   - 请求重发过、又收到了应答时，重发那一次的应答可能还在路上：等一个应答超时（下一次 onTick 起算）
//     再允许发下一个请求，这期间 hasOutstanding() 为真，收到的字节丢掉；
//   - 写命令（功能码 5、6、15、16）的应答要回显同一个地址才算。
class ModbusRtuSession : public Session {
public:
    explicit ModbusRtuSession(const ProtocolName& name);

    static ModbusPoint digitalPoint(int seqInNode, qint64 yxSignalId);
    static ModbusPoint analogPoint(int seqInNode, qint64 ycSignalId);
    static ModbusPoint powerPoint(int seqInNode, qint64 ymSignalId);
    static ModbusPoint controlPoint(int seqInNode, int channelType, qint64 ctrlSignalId);
    static ModbusPoint setpointPoint(int seqInNode, int channelType, qint64 ysSignalId);

    static SessionError bindRead(const ModbusPoint& point, ModbusFunction function, quint8 slave, quint16 quantity, ModbusRequest* req);
    static SessionError bindWriteCoils(const ModbusPoint& point, ModbusFunction function, quint8 slave, const QVector<quint8>& coils, ModbusRequest* req);
    static SessionError bindWriteRegisters(const ModbusPoint& point, ModbusFunction function, quint8 slave, const QVector<quint16>& registers, ModbusRequest* req);

    static SessionError encodeRequest(const ModbusRequest& request, QByteArray* out);
    static SessionError encodeResponse(const ModbusMessage& message, QByteArray* out);
    static SessionError decodeFrame(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out);

    SessionError sendRequest(const ModbusRequest& request, qint64 nowMs, QByteArray* out);
    SessionError feed(const QByteArray& bytes);
    bool takeMessage(ModbusMessage* out);
    SessionTick onTick(qint64 nowMs) override;
    bool hasOutstanding() const override;

private:
    struct Pending {
        bool active;
        quint8 slave;
        int function;
        quint16 channel;
        quint16 quantity;
        PointRole role;
        qint64 signalId;
        int channelType;

        Pending()
            : active(false)
            , slave(0)
            , function(0)
            , channel(0)
            , quantity(0)
            , role(RoleNone)
            , signalId(0)
            , channelType(0)
        {
        }
    };

    void stamp(ModbusMessage* message) const;
    bool echoMatches(const ModbusMessage& message) const;

    Pending m_pending;
    // 等重发那一次的迟到应答过去：m_drain 为真时不发新请求；m_drainUntilMs 为 -1 表示从下一次 onTick 起算。
    bool m_drain;
    qint64 m_drainUntilMs;
    QByteArray m_rx;
    QVector<ModbusMessage> m_messages;
    int m_messageHead;  // takeMessage 已取到的位置，不逐个从队首删除
};

}  // namespace protocol
}  // namespace arp

#endif
