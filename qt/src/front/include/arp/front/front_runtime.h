#ifndef ARP_FRONT_FRONT_RUNTIME_H
#define ARP_FRONT_FRONT_RUNTIME_H

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/port_config_source.h"

namespace arp {
namespace front {

class ControlDispatcher;
class FrontMonitor;
class PortChannel;
class RtdbSink;

// 前置进程的运行体：附着共享实时库，读端口配置，为每个能驱动的端口建通道并启动。
// 各通道的收发接到报文监视通道（proto_debug::monitorChannelName(实例名)），报文监视页按同一
// 实例名订阅。监视通道打不开只写日志，前置照常运行。
// 只装配，不做协议细节；协议细节在各端口通道里。
class FrontRuntime : public QObject {
    Q_OBJECT
public:
    explicit FrontRuntime(QObject* parent = nullptr);
    virtual ~FrontRuntime();

    // 附着实时库实例 instanceName，读配置，启动各端口。附着失败或配置读不出时返回 false。
    bool start(const QString& instanceName, const PortConfigSource& source, QString* error);
    void stop();

    int channelCount() const;

private:
    RtdbSink* m_sink;
    ControlDispatcher* m_dispatcher;
    FrontMonitor* m_monitor;
    QVector<PortChannel*> m_channels;
    bool m_started;
};

}  // namespace front
}  // namespace arp

#endif
