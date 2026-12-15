#ifndef ARP_PROTOCOL_MODBUS_TCP_SESSION_H
#define ARP_PROTOCOL_MODBUS_TCP_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/modbus_types.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

// Modbus TCP：PDU 前加 MBAP。响应的事务号必须与请求一致。功能码与 RTU 相同。
// 事务号对上、内容却不对的应答（读的字节数为 0 或与请求数量不符、单元标识或功能码不对）也算本请求的应答：
// 结束本请求，消息带错误码和请求的信号号交出，不重发；异常应答（功能码 | 0x80）同样结束本请求
// （用户 2026-11-23「修modebus」）。事务号对不上的是迟到的旧应答，交出一条 SessionTransactionMismatch 后接着等。
class ARP_PROTOCOL_EXPORT ModbusTcpSession : public Session {
public:
    explicit ModbusTcpSession(const ProtocolName& name);

    static SessionError bindRead(const ModbusPoint& point, ModbusFunction function, quint8 unitId,
                                 quint16 quantity, ModbusRequest* req);
    static SessionError bindWriteCoils(const ModbusPoint& point, ModbusFunction function,
                                       quint8 unitId, const QVector<quint8>& coils,
                                       ModbusRequest* req);
    static SessionError bindWriteRegisters(const ModbusPoint& point, ModbusFunction function,
                                           quint8 unitId, const QVector<quint16>& registers,
                                           ModbusRequest* req);

    static SessionError encodeRequest(const ModbusRequest& request, quint16 transactionId, QByteArray* out);
    static SessionError encodeResponse(const ModbusMessage& message, quint16 transactionId, QByteArray* out);
    static SessionError decodeFrame(const QByteArray& frame, bool asResponse, int expectQuantity, ModbusMessage* out);

    SessionError sendRequest(const ModbusRequest& request, qint64 nowMs, QByteArray* out);
    SessionError feed(const QByteArray& bytes, int netSide = NetSideNone);
    bool takeMessage(ModbusMessage* out);
    SessionTick onTick(qint64 nowMs) override;
    SessionTick notePathDown(int netSide, qint64 nowMs) override;
    void cancelOutstanding() override;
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
    bool echoMatches(const ModbusMessage& message) const;
    QByteArray* rxBufferForSide(int netSide);

    Pending m_pending;
    quint16 m_nextTransaction;
    QByteArray m_rx;
    QByteArray m_rxB;
    QVector<ModbusMessage> m_messages;
    int m_messageHead;  // takeMessage 已取到的位置，不逐个从队首删除
};

}  // namespace protocol
}  // namespace arp

#endif
