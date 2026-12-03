#ifndef ARP_FRONT_CAN_FRONT_DRIVER_H
#define ARP_FRONT_CAN_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"

namespace arp {
namespace protocol {
class CanSession;
struct CanFrame;
}  // namespace protocol

namespace front {

// CAN 会话驱动：把字节传输收到的字节喂给 CanSession，取出的 CAN 帧以信号发给端口通道。
class ARP_FRONT_IO_EXPORT CanFrontDriver : public SessionDriver {
    Q_OBJECT
public:
    CanFrontDriver(protocol::CanSession* session, ByteTransport* transportA,
                   ByteTransport* transportB, QObject* parent = nullptr);

    protocol::CanSession* can() const;

    bool sendFrame(const protocol::CanFrame& frame, bool expectReply);

signals:
    void frameReceived(const arp::protocol::CanFrame& frame);

protected:
    protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs, int netSide) override;
    void afterFeed() override;
};

}  // namespace front
}  // namespace arp

#endif
