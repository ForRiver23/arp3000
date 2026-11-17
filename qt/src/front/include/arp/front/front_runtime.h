#ifndef ARP_FRONT_FRONT_RUNTIME_H
#define ARP_FRONT_FRONT_RUNTIME_H

#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QVector>

#include <memory>

#include "arp/front/port_config_source.h"

class QTimer;

namespace arp {
namespace front {

class ControlDispatcher;
class DispatchWf;
class FrontMonitor;
class Iec104ForwardChannel;
class PortChannel;
class RtdbSink;

// 前置进程的运行体：附着共享实时库，读端口配置，为每个能驱动的端口建通道并启动；
// 再为每个调度通道建调度转发通道（IEC 104 子站），各采集通道的遥控结果接到它，调度遥控才能拿到设备结果。
// 有调度转发通道时按库里的五防配置装好五防入口（arp_wf），调度遥控写命令前先经它校验。
// 各端口通道的收发接到报文监视通道（proto_debug::monitorChannelName(实例名)），报文监视页按同一
// 实例名订阅。监视通道打不开只写日志，前置照常运行。
// 只装配，不做协议细节；协议细节在各端口通道里。
// 运行期间每秒往实时库段头写一次现场数据心跳（RtdbMng::beatData）：前置停了、崩了，人机看心跳停了
// 就按实时数据中断显示，不把停住的值当现场值。
class FrontRuntime : public QObject {
    Q_OBJECT
public:
    explicit FrontRuntime(QObject* parent = nullptr);
    virtual ~FrontRuntime();

    // 附着实时库实例 instanceName，读配置，启动各端口。附着失败或配置读不出时返回 false。
    bool start(const QString& instanceName, const PortConfigSource& source, QString* error);
    void stop();

    int channelCount() const;
    // 已启动的调度转发通道。
    const QVector<Iec104ForwardChannel*>& forwardChannels() const;

private slots:
    void onBeat();

private:
    void startForwards(const QVector<PortConfig>& forwards, const PortConfigSource& source);

    RtdbSink* m_sink;
    ControlDispatcher* m_dispatcher;
    FrontMonitor* m_monitor;
    QVector<PortChannel*> m_channels;
    QVector<Iec104ForwardChannel*> m_forwards;
    std::unique_ptr<DispatchWf> m_wf;
    QTimer* m_beat;
    bool m_started;
};

}  // namespace front
}  // namespace arp

#endif
