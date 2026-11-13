#ifndef ARP_PROTOCOL_MODBUS_TCP_SESSION_H
#define ARP_PROTOCOL_MODBUS_TCP_SESSION_H

#include "arp/protocol/modbus_types.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

// Modbus TCP：PDU 前加 MBAP。响应的事务号必须与请求一致。功能码与 RTU 相同。
class ModbusTcpSession : public Session {
public:
    explicit ModbusTcpSession(const ProtocolName& name);

    static SessionError encodeRequest(const ModbusRequest& request, quint16 transactionId, QByteArray* out);
    static SessionError encodeResponse(const ModbusMessage& message, quint16 transactionId, QByteArray* out);
    static SessionError decodeFrame(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out);

    SessionError sendRequest(const ModbusRequest& request, qint64 nowMs, QByteArray* out);
    SessionError feed(const QByteArray& bytes, int netSide = NetSideNone);
    bool takeMessage(ModbusMessage* out);
    SessionTick onTick(qint64 nowMs) override;
    SessionTick notePathDown(int netSide, qint64 nowMs) override;
    quint16 nextTransactionId() const;

private:
    struct Pending {
        bool active;
        quint16 transactionId;
        quint8 slave;
        int function;
        quint16 channel;
        quint16 quantity;
        PointRole role;
        qint64 signalId;
        int channelType;

        Pending()
            : active(false)
            , transactionId(0)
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

    Pending m_pending;
    quint16 m_nextTransaction;
    QByteArray m_rx;
    QVector<ModbusMessage> m_messages;
    int m_messageHead;  // takeMessage 已取到的位置，不逐个从队首删除
};

}  // namespace protocol
}  // namespace arp

#endif
