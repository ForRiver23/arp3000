#ifndef ARP_PROTOCOL_MODBUS_RTU_SESSION_H
#define ARP_PROTOCOL_MODBUS_RTU_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/modbus_types.h"
#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

// Modbus RTU：地址、功能码、CRC16。串口参数来自 CFGCOMMPORT。
// RTU 没有事务号，应答只能按从站、功能码、长度对上请求，所以：
//   - 请求重发过、又收到了应答时，重发那一次的应答可能还在路上：等到最后一次发出后满一个应答超时
//     再允许发下一个请求，这期间 hasOutstanding() 为真，收到的字节丢掉；
//   - 写命令（功能码 5、6、15、16）的应答要回显同一个地址才算；
//   - 校验对、从站与功能码对上、但内容不对的应答（读的字节数为 0 或与请求数量不符）也算本请求的应答：
//     结束本请求，消息带错误码和请求的信号号交出，不重发（用户 2026-11-23「修modebus」）。
//     异常应答（功能码 | 0x80）同样结束本请求，消息的 exception 为真。
class ARP_PROTOCOL_EXPORT ModbusRtuSession : public Session {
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
    // 带网侧的喂入重载：双串口主备切换时丢弃非工作侧的干扰/回显字节，避免污染接收缓冲。
    SessionError feed(const QByteArray& bytes, int netSide);
    bool takeMessage(ModbusMessage* out);
    SessionTick onTick(qint64 nowMs) override;
    bool hasOutstanding() const override;
    void cancelOutstanding() override;
    void cancelUnsent() override;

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
    void finishPending(int netSide);
    bool echoMatches(const ModbusMessage& message) const;
    QByteArray* rxBufferForSide(int netSide);

    Pending m_pending;
    // 等重发那一次的迟到应答过去：m_drain 为真时不发新请求，到 m_drainUntilMs（最后一次发出 + 应答超时）为止。
    bool m_drain;
    qint64 m_drainUntilMs;
    qint64 m_lastNowMs;
    // 撤销在途读请求后保留单从站同形状读防撞窗口，不阻塞其它从站与写操作，防迟到应答串点。
    quint8 m_staleSlave;
    int m_staleFunction;
    int m_staleReadBytes;
    qint64 m_staleUntilMs;
    // 双主并行（DualRunParallel）下先结案一侧后，另一侧在途旧应答窗口内拒收模糊读回包。
    qint64 m_sideStaleUntilMs[2];
    QByteArray m_rx;
    QByteArray m_rxB;
    QVector<ModbusMessage> m_messages;
    int m_messageHead;  // takeMessage 已取到的位置，不逐个从队首删除
};

}  // namespace protocol
}  // namespace arp

#endif
