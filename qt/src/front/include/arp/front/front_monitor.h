#ifndef ARP_FRONT_FRONT_MONITOR_H
#define ARP_FRONT_FRONT_MONITOR_H

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>

#include "arp/front/export.h"
#include "arp/front/port_status_tracker.h"

namespace arp {
namespace proto_debug {
class MonitorPublisher;
}

namespace front {

class Iec104ForwardChannel;
class PortChannel;
struct PortConfig;

// 报文监视的前置一侧：把各端口通道收发的字节按规约切帧、归类，封成 proto_debug::DebugRecord，
// 经监视通道（proto_debug::MonitorPublisher）推给报文监视页。
// 记录带端口号（CFGCOMMPORT.PORTID）、规约号（PORTPROTOCOLID），报文走的网侧写在 boundNet
// （1 为 A 网、2 为 B 网，与 BOUNDNET 的取值一致），两侧通断写在 card1Status、card2Status。
// 没有订阅方时什么也不拼，不拖慢规约收发。
// 另推各端口的状态（proto_debug::PortStatus）：通断、断开起始时刻和前置启动以来的累计收发帧数。
// 订阅方连上时先收到全部端口的；之后某个端口通断一变就推这个端口的，收发计数变了的每秒推一次
// （见 PortStatusTracker）。收发帧数没有订阅方时也数，只数帧不拼记录。
class ARP_FRONT_IO_EXPORT FrontMonitor : public QObject {
    Q_OBJECT
public:
    explicit FrontMonitor(QObject* parent = nullptr);

    bool listen(const QString& channelName, QString* error);
    int clientCount() const;
    // 接上一个端口通道的收发和链路状态。channel 由调用方持有；通道删掉后这个端口按断开记。
    void watch(PortChannel* channel);
    // 接上一个调度转发通道的收发和链路状态，使监控口在报文监视页可见真实通断与收发帧。
    void watch(Iec104ForwardChannel* channel);
    // 一个端口当前的状态；没接过时返回假。
    bool portStatus(qint64 portId, proto_debug::PortStatus* status) const;

private:
    void publish(const PortChannel* channel, bool sent, int netSide, const QByteArray& bytes);
    void publishBytes(const PortConfig& config, int card1State, int card2State, bool sent,
                      int netSide, const QByteArray& bytes,
                      const QString& peerEndpoint = QString());
    void noteLinkState(qint64 portId, int linkState);
    void publishPortChanges();

    proto_debug::MonitorPublisher* m_publisher;
    PortStatusTracker m_ports;
    // 收发计数按这个周期推，不随每帧推。
    QTimer m_countTimer;
};

}  // namespace front
}  // namespace arp

#endif
