#include "arp/front/iec104_front_driver.h"

#include "arp/protocol/iec104_session.h"

namespace arp {
namespace front {

namespace {

// 总召唤命令的传送原因 6（激活）。与仿真对端的确认约定一致。
const int kActivationCot = 6;

}  // namespace

Iec104FrontDriver::Iec104FrontDriver(protocol::Iec104Session* session, ByteTransport* transport,
                                     QObject* parent)
    : SessionDriver(session, transport, parent)
{
}

protocol::Iec104Session* Iec104FrontDriver::iec104() const
{
    return static_cast<protocol::Iec104Session*>(session());
}

bool Iec104FrontDriver::startDt()
{
    QByteArray frame;
    const protocol::SessionError error = iec104()->encodeStartDt(nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::stopDt()
{
    QByteArray frame;
    const protocol::SessionError error = iec104()->encodeStopDt(nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::generalInterrogation(quint8 qoi)
{
    QByteArray frame;
    const protocol::SessionError error = iec104()->encodeGeneralInterrogation(
        qoi, static_cast<quint8>(kActivationCot), nowMs(), &frame);
    return writeEncoded(error, frame);
}

protocol::SessionError Iec104FrontDriver::feedSession(const QByteArray& bytes, qint64 nowMs)
{
    return iec104()->feed(bytes, nowMs, protocol::NetSideNone);
}

void Iec104FrontDriver::takeQueued(QVector<QByteArray>* frames)
{
    if (frames != nullptr) {
        *frames = iec104()->pullOutgoing();
    }
}

void Iec104FrontDriver::afterFeed()
{
    protocol::Iec104Apdu apdu;
    while (iec104()->takeApdu(&apdu)) {
        emit apduReceived(apdu);
    }
}

void Iec104FrontDriver::onOpened()
{
    startDt();
}

}  // namespace front
}  // namespace arp
