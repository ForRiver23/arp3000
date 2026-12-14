#ifndef ARP_FRONT_IEC103_FRONT_DRIVER_H
#define ARP_FRONT_IEC103_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"
#include "arp/protocol/iec103_session.h"

#include <QtCore/QDateTime>

namespace arp {
namespace front {

// IEC 60870-5-103 主站驱动（串口）。字节交给会话解帧，每解出一帧发 frameReceived。
// 复位链路、总召唤、一级数据召唤由通道按轮询节奏调用。
class ARP_FRONT_IO_EXPORT Iec103FrontDriver : public SessionDriver {
    Q_OBJECT
public:
    Iec103FrontDriver(protocol::Iec103Session* session, ByteTransport* transportA,
                      ByteTransport* transportB, QObject* parent = nullptr);

    protocol::Iec103Session* iec103() const;

    bool sendResetLink();
    bool sendGeneralInterrogation(quint8 scn);
    // dataClass 为 1 或 2，对应一级、二级用户数据召唤。
    bool sendClassPoll(int dataClass);
    bool sendTimeSync(const QDateTime& time);
    bool sendGeneralCommand(int fun, int inf, quint8 dco, quint8 rii);
    bool sendGenericRead(int inf, quint8 rii,
                         const QVector<protocol::Iec103GenericQuery>& queries);
    bool sendGenericReadSingle(quint8 group, quint8 entry, quint8 kod, quint8 rii);
    bool sendGenericWrite(int inf, quint8 rii,
                          const QVector<protocol::Iec103GenericItem>& items);

signals:
    void frameReceived(const arp::protocol::Iec103Frame& frame);

protected:
    protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs, int netSide) override;
    void afterFeed() override;
};

}  // namespace front
}  // namespace arp

#endif
