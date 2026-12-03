#ifndef ARP_FRONT_PORT_STATUS_TRACKER_H
#define ARP_FRONT_PORT_STATUS_TRACKER_H

#include <QtCore/QDateTime>
#include <QtCore/QMap>
#include <QtCore/QSet>
#include <QtCore/QVector>

#include "arp/front/export.h"
#include "arp/proto_debug/monitor_types.h"

namespace arp {
namespace front {

// 报文监视的端口状态账本：每个端口（CFGCOMMPORT.PORTID）的通断、断开起始时刻和累计收发帧数。
// 只记账，不碰通道和套接字：FrontMonitor 把端口通道的链路状态和收发帧数喂进来，
// 再把变了的状态推给订阅方。
// 通 = 规约链路已建立（protocol::LinkStateUp：IEC 104 收到 STARTDT 确认、Modbus 收到正确应答、
// IEC 103 链路复位得到确认）；其余（连接中、STOPDT 后的停止、超时、所有侧断开）都算断。
// 断开起始：端口接进来时还没通，从接进来的时刻算；通了以后再断，从断的时刻算。
// 累计收发帧数：从端口接进来（前置启动）起累计，按报文监视的切帧数（一帧一条报文记录），
// 不管有没有订阅方都数。
class ARP_FRONT_IO_EXPORT PortStatusTracker
{
public:
    PortStatusTracker();

    // 接进一个端口：按断开记，断开起始为 now，收发计数为 0。已经接过的不动。
    void addPort(qint64 portId, const QDateTime& now);
    // 端口的链路状态（protocol::LinkState 的原始值）。没接过的端口先接进来。通断变了返回真。
    bool noteLinkState(qint64 portId, int linkState, const QDateTime& now);
    // 端口收到（sent 为假）或发出了 frames 帧。没接过的端口不记。
    void addFrames(qint64 portId, bool sent, int frames);
    // 变过、还没取走的端口状态，按端口号从小到大，time 填 now。取走后清掉标记。
    QVector<proto_debug::PortStatus> takeChanged(const QDateTime& now);
    // 一个端口当前的状态；没接过时返回假，status 不变。
    bool status(qint64 portId, proto_debug::PortStatus* status) const;

private:
    QMap<qint64, proto_debug::PortStatus> m_ports;
    QSet<qint64> m_changed;
};

}  // namespace front
}  // namespace arp

#endif
