#ifndef ARP_FRONT_FRONT_MONITOR_H
#define ARP_FRONT_FRONT_MONITOR_H

#include <QtCore/QByteArray>
#include <QtCore/QObject>
#include <QtCore/QString>

namespace arp {
namespace proto_debug {
class MonitorPublisher;
}

namespace front {

class PortChannel;

// 报文监视的前置一侧：把各端口通道收发的字节按规约切帧、归类，封成 proto_debug::DebugRecord，
// 经监视通道（proto_debug::MonitorPublisher）推给报文监视页。
// 记录带端口号（CFGCOMMPORT.PORTID）、规约号（PORTPROTOCOLID），报文走的网侧写在 boundNet
// （1 为 A 网、2 为 B 网，与 BOUNDNET 的取值一致），两侧通断写在 card1Status、card2Status。
// 没有订阅方时什么也不拼，不拖慢规约收发。
class FrontMonitor : public QObject {
    Q_OBJECT
public:
    explicit FrontMonitor(QObject* parent = nullptr);

    bool listen(const QString& channelName, QString* error);
    int clientCount() const;
    // 接上一个端口通道的收发。channel 由调用方持有。
    void watch(PortChannel* channel);

private:
    void publish(const PortChannel* channel, bool sent, int netSide, const QByteArray& bytes);

    proto_debug::MonitorPublisher* m_publisher;
};

}  // namespace front
}  // namespace arp

#endif
