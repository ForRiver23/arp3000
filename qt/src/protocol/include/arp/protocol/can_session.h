#ifndef ARP_PROTOCOL_CAN_SESSION_H
#define ARP_PROTOCOL_CAN_SESSION_H

#include "arp/protocol/export.h"

#include "arp/protocol/session.h"

namespace arp {
namespace protocol {

// 经典 CAN 帧。数据长度不超过 8。帧标识宽度由 CFGCOMMPORT.PARACANMODE 决定，
// 速率由 PARACANSPEED 带出，不写入标识。
// 会话字节：0xCA | flags | 标识 4 字节大端 | dlc | data[dlc]
// flags bit0 = IDE，bit1 = RTR。这是端口上的帧映像，不是新的协议表。
struct ARP_PROTOCOL_EXPORT CanFrame {
    quint32 identifier;
    bool extended;
    bool remote;
    quint8 dlc;
    quint8 data[8];
    int PARACANMODE;
    int PARACANSPEED;
    PointRole role;
    int channel;
    SessionError error;

    CanFrame();
};

class ARP_PROTOCOL_EXPORT CanSession : public Session {
public:
    explicit CanSession(const ProtocolName& name);

    // channel >= 0 时，帧标识必须等于该通道号。channel < 0 时只检查标识宽度。
    SessionError encode(const CanFrame& frame, qint64 nowMs, bool expectReply, QByteArray* out);
    SessionError feed(const QByteArray& bytes);
    bool takeFrame(CanFrame* out);
    SessionTick onTick(qint64 nowMs) override;
    void cancelOutstanding() override;

private:
    quint32 m_pendingId;
    QByteArray m_rx;
    QVector<CanFrame> m_frames;
    int m_frameHead;  // takeFrame 已取到的位置，不逐个从队首删除
};

}  // namespace protocol
}  // namespace arp

#endif
