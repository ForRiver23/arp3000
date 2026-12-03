#ifndef ARP_FRONT_MEMORY_PORT_CONFIG_SOURCE_H
#define ARP_FRONT_MEMORY_PORT_CONFIG_SOURCE_H

#include "arp/front/export.h"
#include "arp/front/port_config_source.h"

namespace arp {
namespace front {

// 内存中的端口配置，供自检和本地试验使用。
class ARP_FRONT_IO_EXPORT MemoryPortConfigSource : public PortConfigSource {
public:
    explicit MemoryPortConfigSource(const QVector<PortConfig>& ports);

    bool load(QVector<PortConfig>* ports, QString* error) const override;

private:
    QVector<PortConfig> m_ports;
};

}  // namespace front
}  // namespace arp

#endif
