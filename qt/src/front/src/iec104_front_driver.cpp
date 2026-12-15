#include "arp/front/iec104_front_driver.h"

#include "arp/protocol/iec104_asdu.h"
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
    if (iec104()->linkState() != protocol::LinkStateUp
        || iec104()->direction() == protocol::Iec104ReceiveOnly) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const quint16 ca =
        commonAddress >= 0 ? static_cast<quint16>(commonAddress) : iec104()->commonAddress();
    protocol::Iec104Object object;
    object.infoByte = qoi;
    protocol::Iec104AsduBuilder builder(protocol::C_IC_NA_1, static_cast<quint8>(kActivationCot),
                                        ca, false, iec104()->timeSpec());
    if (!builder.append(object)) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    // 走会话发送队列：单口挂超过 k(12) 个公共地址时按窗口平滑排发，避免触发 SessionBusy 每 5 秒重来。
    const protocol::SessionError error = iec104()->queueAsdu(builder.asdu(), nowMs());
    if (error != protocol::SessionOk) {
        reportSessionError(error);
        return false;
    }
    flushQueued();
    return true;
}

bool Iec104FrontDriver::counterInterrogation(quint8 qcc, int commonAddress)
{
    if (iec104()->linkState() != protocol::LinkStateUp
        || iec104()->direction() == protocol::Iec104ReceiveOnly) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const quint16 ca =
        commonAddress >= 0 ? static_cast<quint16>(commonAddress) : iec104()->commonAddress();
    protocol::Iec104Object object;
    object.infoByte = qcc;
    protocol::Iec104AsduBuilder builder(protocol::C_CI_NA_1, static_cast<quint8>(kActivationCot),
                                        ca, false, iec104()->timeSpec());
    if (!builder.append(object)) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const protocol::SessionError error = iec104()->queueAsdu(builder.asdu(), nowMs());
    if (error != protocol::SessionOk) {
        reportSessionError(error);
        return false;
    }
    flushQueued();
    return true;
}

bool Iec104FrontDriver::command(int typeId, const protocol::Iec104Object& object, quint8 cot,
                                int commonAddress)
{
    if (iec104()->linkState() != protocol::LinkStateUp
        || iec104()->direction() == protocol::Iec104ReceiveOnly || object.pointId > 0xFFFFFFu) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const quint16 ca =
        commonAddress >= 0 ? static_cast<quint16>(commonAddress) : iec104()->commonAddress();
    protocol::Iec104AsduBuilder builder(typeId, cot, ca, false, iec104()->timeSpec());
    if (!builder.append(object)) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    // 遥控/遥调走会话高优先级队列：多 CA 总召或数据帧占满 k(12) 窗口时插队等待确认后发出，不直接报忙失败。
    const protocol::SessionError error =
        iec104()->queueHighPriorityAsdu(builder.asdu(), nowMs());
    if (error != protocol::SessionOk) {
        reportSessionError(error);
        return false;
    }
    flushQueued();
    return true;
}

bool Iec104FrontDriver::clockSync(const QDateTime& time, int commonAddress)
{
    if (iec104()->linkState() != protocol::LinkStateUp
        || iec104()->direction() == protocol::Iec104ReceiveOnly) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const quint16 ca =
        commonAddress >= 0 ? static_cast<quint16>(commonAddress) : iec104()->commonAddress();
    protocol::Iec104Object object;
    object.absoluteTime = time;
    protocol::Iec104AsduBuilder builder(protocol::C_CS_NA_1, static_cast<quint8>(kActivationCot),
                                        ca, false, iec104()->timeSpec());
    if (!builder.append(object)) {
        reportSessionError(protocol::SessionRejected);
        return false;
    }
    const protocol::SessionError error = iec104()->queueAsdu(builder.asdu(), nowMs());
    if (error != protocol::SessionOk) {
        reportSessionError(error);
        return false;
    }
    flushQueued();
    return true;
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
    // 双网切换模式下若 B 网先连上，notePathDown(A) 触发的 failover 已排队发出 STARTDT（进入 LinkStateOpening），不重复双发。
    if (iec104()->direction() == protocol::Iec104Duplex
        && iec104()->linkState() != protocol::LinkStateOpening
        && iec104()->linkState() != protocol::LinkStateUp) {
        startDt();
    }
}

}  // namespace front
}  // namespace arp
