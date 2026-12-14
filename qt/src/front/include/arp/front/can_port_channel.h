#ifndef ARP_FRONT_CAN_PORT_CHANNEL_H
#define ARP_FRONT_CAN_PORT_CHANNEL_H

#include "arp/front/export.h"
#include "arp/front/port_channel.h"

#include <QtCore/QTimer>

namespace arp {
namespace protocol {
class CanSession;
struct CanFrame;
}  // namespace protocol

namespace front {

class CanFrontDriver;

// CAN 总线端口通道（经串口或以太网 CAN 网关，帧格式与 CanSession 一致）。
// 按 POLLINGINTV 逐点发远程帧（RTR）轮询点表，也接收对端主动上送的数据帧：
//   - 遥信（RoleDigital）：数据首字节非 0 为合（1），0 为分（0）；
//   - 遥测（RoleAnalog）：4 字节及以上按大端 IEEE 754 浮点，2 字节按大端有符号 16 位整数，1 字节按无符号 8 位；
//   - 遥脉（RolePower）：4 字节及以上按大端无符号 32 位整数，2 字节按大端无符号 16 位，1 字节按无符号 8 位。
// 遥控/设点（执行一步）按绑定的 CAN 标识下发数据帧并等同标识应答帧；选择、撤销直接回报成功。
class ARP_FRONT_IO_EXPORT CanPortChannel : public PortChannel {
    Q_OBJECT
public:
    CanPortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~CanPortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;
    bool handleLinkTimeout() override;
    bool supportsCommand(const ControlBinding& binding,
                         const rtdb::CommandValue& command) const override;
    bool isControlBusy() const override;
    bool startScheduledCommand(const ScheduledCommand& item) override;

private slots:
    void onPollTimer();
    void onFrame(const arp::protocol::CanFrame& frame);
    void onControlTimer();

private:
    struct PendingControl {
        bool active;
        qint64 ctrlSignalId;
        int pointId;
        int controlStep;
        quint8 expectedDlc;
        quint8 expectedData[8];
        qint64 deadlineMs;

        PendingControl()
            : active(false)
            , ctrlSignalId(0)
            , pointId(0)
            , controlStep(0)
            , expectedDlc(0)
            , deadlineMs(0)
        {
            for (int i = 0; i < 8; ++i) {
                expectedData[i] = 0;
            }
        }
    };

    void finishControl(int result);

    protocol::CanSession* m_can;
    CanFrontDriver* m_canDriver;
    QTimer m_pollTimer;
    QTimer m_controlTimer;
    int m_nextPoint;
    int m_activePollPoint;
    QSet<int> m_failedPoints;
    PendingControl m_pending;
};

}  // namespace front
}  // namespace arp

#endif
