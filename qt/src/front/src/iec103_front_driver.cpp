#include "arp/front/iec103_front_driver.h"

#include "arp/protocol/iec103_session.h"

namespace arp {
namespace front {

Iec103FrontDriver::Iec103FrontDriver(protocol::Iec103Session* session, ByteTransport* transportA,
                                     ByteTransport* transportB, QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
{}

protocol::Iec103Session* Iec103FrontDriver::iec103() const
{
    return static_cast<protocol::Iec103Session*>(session());
}

bool Iec103FrontDriver::sendResetLink()
{
    QByteArray frame;
    const protocol::SessionError error = iec103()->encodeResetLink(nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendGeneralInterrogation(quint8 scn)
{
    QByteArray frame;
    const protocol::SessionError error = iec103()->encodeGeneralInterrogation(scn, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendClassPoll(int dataClass)
{
    QByteArray frame;
    const protocol::SessionError error = iec103()->encodeClassPoll(dataClass, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendTimeSync(const QDateTime& time)
{
    QByteArray frame;
    const protocol::SessionError error = iec103()->encodeTimeSync(time, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendGeneralCommand(int fun, int inf, quint8 dco, quint8 rii)
{
    QByteArray frame;
    const protocol::SessionError error =
        iec103()->encodeGeneralCommand(fun, inf, dco, rii, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendGenericRead(int inf, quint8 rii,
                                        const QVector<protocol::Iec103GenericQuery>& queries)
{
    QByteArray frame;
    const protocol::SessionError error =
        iec103()->encodeGenericRead(inf, rii, queries, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendGenericReadSingle(quint8 group, quint8 entry, quint8 kod, quint8 rii)
{
    QByteArray frame;
    const protocol::SessionError error =
        iec103()->encodeGenericReadSingle(group, entry, kod, rii, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec103FrontDriver::sendGenericWrite(int inf, quint8 rii,
                                         const QVector<protocol::Iec103GenericItem>& items)
{
    QByteArray frame;
    const protocol::SessionError error =
        iec103()->encodeGenericWrite(inf, rii, items, nowMs(), &frame);
    return writeEncoded(error, frame);
}

protocol::SessionError Iec103FrontDriver::feedSession(const QByteArray& bytes, qint64, int netSide)
{
    return iec103()->feed(bytes, netSide);
}

void Iec103FrontDriver::afterFeed()
{
    protocol::Iec103Frame frame;
    while (iec103()->takeFrame(&frame)) {
        emit frameReceived(frame);
    }
}

}  // namespace front
}  // namespace arp
