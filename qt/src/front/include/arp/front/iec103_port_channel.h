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

// IEC 60870-5-103 端口（串口，非平衡方式）。会话建好后：先复位链路，再总召唤一次，之后每个轮询周期召唤
// 二级数据（循环被测值）；子站应答里 ACD=1（有一级数据：总召唤数据、变位、事件）时立即召唤一级数据，直到 ACD=0。
// 收到的数据帧按 FUN/INF 找点：遥信（类型 1、2）写 RoleDigital 的点，DPI 不是 1、2 时品质置 IV；
// 自发（COT 1）和操作引起（COT 11、12）的带时标遥信同时进 SOE 队列，时标取 CP32（日期取本机当天）；
// 被测值（类型 3、9）一帧多个，第 i 个写点号 iec103PointKey(FUN, INF + i)，ER 置 IV、OV 置 OV。
// 总召唤周期取端口的 GIPERIOD（与 IEC 104 同一套键，库里端口保留信息或本机 front.ini），缺省 15 分钟，0 不再周期召唤。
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
    void writeDigitalFrame(const protocol::Iec103Frame& frame, qint64 nowMs);
    void writeMeasurands(const protocol::Iec103Frame& frame, qint64 nowMs);

    protocol::Iec103Session* m_iec103;
    Iec103FrontDriver* m_iec103Driver;
    QTimer m_pollTimer;
    bool m_resetSent;
    bool m_giSent;
    // 上一个应答的 ACD：子站有一级数据等着召唤。
    bool m_class1Pending;
    // 下一次周期总召唤的时刻（毫秒），0 表示不周期召唤。
    qint64 m_nextGiMs;
};

}  // namespace front
}  // namespace arp

#endif
