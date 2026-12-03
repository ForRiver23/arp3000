#ifndef ARP_FRONT_IEC61850_FRONT_DRIVER_H
#define ARP_FRONT_IEC61850_FRONT_DRIVER_H

#include "arp/front/export.h"
#include "arp/front/session_driver.h"
#include "arp/protocol/iec61850_session.h"

namespace arp {
namespace front {

// IEC 61850 MMS 前置会话驱动：将 Iec61850ClientSession 与 A/B 双网传输粘合，
// 转发收到的 MMS 报告、控制回执与 BRCB EntryID 更新事件。
class ARP_FRONT_IO_EXPORT Iec61850FrontDriver : public SessionDriver {
    Q_OBJECT
public:
    Iec61850FrontDriver(protocol::Iec61850ClientSession* session, ByteTransport* transportA,
                        ByteTransport* transportB, QObject* parent = nullptr);

    protocol::Iec61850ClientSession* iec61850() const;

    bool requestControl(qint64 ctrlSignalId, const QString& mmsVarName, int controlStep,
                        bool ctlBoolVal, int ctlValMode, double numericVal, quint8 checkBits);

signals:
    void reportReceived(const arp::protocol::Iec61850ReportEvent& event);
    void controlEventReceived(const arp::protocol::Iec61850ControlEvent& event);
    void entryIdUpdated(const QString& rcbKey, const QByteArray& entryId);

protected:
    protocol::SessionError feedSession(const QByteArray& bytes, qint64 nowMs, int netSide) override;
    void takeQueued(QVector<QByteArray>* frames, QVector<int>* sides) override;
    void afterFeed() override;
    void onOpened() override;

private:
    void drainEvents();
};

}  // namespace front
}  // namespace arp

#endif
