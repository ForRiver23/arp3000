#ifndef ARP_FRONT_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_PORT_CONFIG_SOURCE_H

#include <QtCore/QString>
#include <QtCore/QVector>

#include "arp/front/port_config.h"

namespace arp {
namespace front {

// 端口配置的来源。L1-2 有内存实现和读 front.ini 的实现；L1-3 换成 arp_config 的实现。
class PortConfigSource {
public:
    virtual ~PortConfigSource() {}

    // 读出全部端口。失败时 error 给出原因。
    virtual bool load(QVector<PortConfig>* ports, QString* error) const = 0;
};

}  // namespace front
}  // namespace arp

#endif
