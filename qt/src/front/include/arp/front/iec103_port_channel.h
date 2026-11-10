#ifndef ARP_FRONT_IEC103_PORT_CHANNEL_H
#define ARP_FRONT_IEC103_PORT_CHANNEL_H

#include "arp/front/port_channel.h"

#include <QtCore/QTimer>

namespace arp {
namespace protocol {
class Iec103Session;
struct Iec103Frame;
}  // namespace protocol

namespace front {

class Iec103FrontDriver;

// IEC 60870-5-103 端口（串口）。会话建好后，每个轮询周期做一件事：
// 先复位链路，再总召唤一次，之后每周期召唤一级用户数据。收到的数据帧按 FUN/INF 找点：
// 遥信（类型 1、2）写 RoleDigital 的点，遥测（类型 9）写 RoleAnalog 的点，点号为 iec103PointKey(FUN, INF)。
// 103 本端口不做遥控下行，遥控命令按不支持处理。
class Iec103PortChannel : public PortChannel {
    Q_OBJECT
public:
    Iec103PortChannel(const PortConfig& config, RtdbSink* sink, QObject* parent = nullptr);
    virtual ~Iec103PortChannel();

protected:
    bool buildSession() override;
    void destroySession() override;

private slots:
    void onPollTimer();
    void onFrame(const arp::protocol::Iec103Frame& frame);
    // 一侧连上或断开：会话可能换了发送侧，重新复位链路并总召唤，让数据经新的侧更新。
    void onSideChanged(int netSide, bool up);

private:
    protocol::Iec103Session* m_iec103;
    Iec103FrontDriver* m_iec103Driver;
    QTimer m_pollTimer;
    bool m_resetSent;
    bool m_giSent;
};

}  // namespace front
}  // namespace arp

#endif
