#ifndef ARP_FRONT_IEC104_PORT_CHANNEL_H
#define ARP_FRONT_IEC104_PORT_CHANNEL_H

#include "arp/front/port_channel.h"

#include <QtCore/QTimer>

namespace arp {
namespace protocol {
class Iec104Session;
struct Iec104Apdu;
}  // namespace protocol

namespace front {

class Iec104FrontDriver;

// IEC 60870-5-104 主站端口。链路建立后发站总召唤；收到的遥信、遥测和带时标的遥信变位写实时库。
// 遥控按选择-执行（SBO）下发：选择为 S/E=1，激活（COT 6）；执行为 S/E=0；撤销为 S/E=0、COT 8。
// 选择在 controlTimeoutMs 内有效，超时后执行被拒绝，选择清除。等待确认超过同样的时间判超时。
class Iec104PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec104PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec104PortChannel();

    bool handleCommand(const ControlBinding& binding, const rtdb::CommandValue& command) override;

protected:
    bool buildSession() override;
    void destroySession() override;
    void onLinkUp() override;

private slots:
    void onApdu(const arp::protocol::Iec104Apdu& apdu);
    void onControlTimer();

private:
    // 已发出、等待确认的遥控。
    struct PendingControl {
        bool active;
        qint64 ctrlSignalId;
        int controlStep;
        int pointId;
        bool doubleCommand;
        qint64 deadlineMs;

        PendingControl()
            : active(false)
            , ctrlSignalId(0)
            , controlStep(0)
            , pointId(0)
            , doubleCommand(false)
            , deadlineMs(0)
        {
        }
    };

    // 选择成功后的有效窗口。
    struct Selection {
        bool active;
        qint64 ctrlSignalId;
        int pointId;
        qint64 deadlineMs;

        Selection() : active(false), ctrlSignalId(0), pointId(0), deadlineMs(0) {}
    };

    bool sendControl(const ControlBinding& binding, const rtdb::CommandValue& command, int controlStep,
                     quint8 cot, bool select);
    void onControlConfirm(const protocol::Iec104Apdu& apdu);
    void finishControl(int result);
    void writeDigitalApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs);
    void writeAnalogApdu(const protocol::Iec104Apdu& apdu, qint64 timeMs);

    protocol::Iec104Session* m_iec104;
    Iec104FrontDriver* m_iecDriver;
    PendingControl m_pending;
    Selection m_selection;
    QTimer m_controlTimer;
};

}  // namespace front
}  // namespace arp

#endif
