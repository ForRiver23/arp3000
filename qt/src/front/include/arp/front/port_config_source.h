#ifndef ARP_FRONT_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_PORT_CONFIG_SOURCE_H

#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/port_config.h"

namespace arp {
namespace front {

// 端口配置的来源：内存实现、读 front.ini 的实现、经 arp_config 读库的实现。
class PortConfigSource {
public:
    virtual ~PortConfigSource() {}

    // 读出全部采集端口。失败时 error 给出原因。
    virtual bool load(QVector<PortConfig>* ports, QString* error) const = 0;

    // 采集端口和调度转发通道一次读出（前置进程用这个）。缺省只有采集端口、没有调度转发；
    // 读库的来源覆盖它，免得读两遍库。
    virtual bool loadChannels(QVector<PortConfig>* ports, QVector<PortConfig>* forwards,
                              QString* error) const
    {
        forwards->clear();
        return load(ports, error);
    }
};

}  // namespace front
}  // namespace arp

#endif
