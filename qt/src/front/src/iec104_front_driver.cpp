#include "arp/front/iec104_front_driver.h"

#include "arp/protocol/iec104_session.h"

namespace arp {
namespace front {

namespace {

// 总召唤命令的传送原因 6（激活）。与仿真对端的确认约定一致。
const int kActivationCot = 6;

}  // namespace

Iec104FrontDriver::Iec104FrontDriver(protocol::Iec104Session* session, ByteTransport* transportA,
                                     ByteTransport* transportB, QObject* parent)
    : SessionDriver(session, transportA, transportB, parent)
{}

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
    const bool sent = writeEncoded(error, frame);
    if (sent) {
        flushQueued();
    }
    return sent;
}

bool Iec104FrontDriver::generalInterrogation(quint8 qoi, int commonAddress)
{
    QByteArray frame;
    const protocol::SessionError error =
        commonAddress >= 0
            ? iec104()->encodeGeneralInterrogationAt(static_cast<quint16>(commonAddress), qoi,
                                                     static_cast<quint8>(kActivationCot), nowMs(),
                                                     &frame)
            : iec104()->encodeGeneralInterrogation(qoi, static_cast<quint8>(kActivationCot),
                                                   nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::counterInterrogation(quint8 qcc, int commonAddress)
{
    QByteArray frame;
    const protocol::SessionError error =
        commonAddress >= 0
            ? iec104()->encodeCounterInterrogationAt(static_cast<quint16>(commonAddress), qcc,
                                                     static_cast<quint8>(kActivationCot), nowMs(),
                                                     &frame)
            : iec104()->encodeCounterInterrogation(qcc, static_cast<quint8>(kActivationCot),
                                                   nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::command(int typeId, const protocol::Iec104Object& object, quint8 cot,
                                int commonAddress)
{
    QByteArray frame;
    const protocol::SessionError error =
        commonAddress >= 0
            ? iec104()->encodeObjectAt(static_cast<quint16>(commonAddress), typeId, cot, object,
                                       nowMs(), &frame)
            : iec104()->encodeObject(typeId, cot, object, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::clockSync(const QDateTime& time, int commonAddress)
{
    QByteArray frame;
    const protocol::SessionError error =
        commonAddress >= 0
            ? iec104()->encodeTimeSyncAt(static_cast<quint16>(commonAddress), time,
                                         static_cast<quint8>(kActivationCot), nowMs(), &frame)
            : iec104()->encodeTimeSync(time, static_cast<quint8>(kActivationCot), nowMs(), &frame);
    return writeEncoded(error, frame);
}

protocol::SessionError Iec104FrontDriver::feedSession(const QByteArray& bytes, qint64 nowMs,
                                                      int netSide)
{
    return iec104()->feed(bytes, nowMs, netSide);
}

bool Iec104FrontDriver::singleCommand(quint32 pointId, quint8 sco, quint8 cot) {
    QByteArray frame;
    const protocol::SessionError error =
        iec104()->encodeSingleCommand(pointId, sco, cot, nowMs(), &frame);
    return writeEncoded(error, frame);
}

bool Iec104FrontDriver::doubleCommand(quint32 pointId, quint8 dco, quint8 cot) {
    QByteArray frame;
    const protocol::SessionError error =
        iec104()->encodeDoubleCommand(pointId, dco, cot, nowMs(), &frame);
    return writeEncoded(error, frame);
}

void Iec104FrontDriver::takeQueued(QVector<QByteArray>* frames, QVector<int>* sides)
{
    if (frames != nullptr && sides != nullptr) {
        iec104()->takeOutgoing(frames, sides);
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
    // 单向链路（正向隔离）不发 STARTDT：只收方从不发帧。
    if (iec104()->direction() == protocol::Iec104Duplex) {
        startDt();
    }
}

}  // namespace front
}  // namespace arp
