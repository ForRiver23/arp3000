#include "arp/front/can_front_driver.h"

#include "arp/protocol/can_session.h"

namespace arp {
namespace front {

CanFrontDriver::CanFrontDriver(protocol::CanSession* session, ByteTransport* transportA,
                               ByteTransport* transportB, QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
{
}

protocol::CanSession* CanFrontDriver::can() const
{
    return static_cast<protocol::CanSession*>(session());
}

bool CanFrontDriver::sendFrame(const protocol::CanFrame& frame, bool expectReply)
{
    QByteArray bytes;
    const protocol::SessionError error = can()->encode(frame, nowMs(), expectReply, &bytes);
    return writeEncoded(error, bytes);
}

protocol::SessionError CanFrontDriver::feedSession(const QByteArray& bytes, qint64, int)
{
    return can()->feed(bytes);
}

void CanFrontDriver::afterFeed()
{
    protocol::CanFrame frame;
    while (can()->takeFrame(&frame)) {
        emit frameReceived(frame);
    }
}

}  // namespace front
}  // namespace arp
