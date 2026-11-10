#include "arp/front/memory_port_config_source.h"

namespace arp {
namespace front {

MemoryPortConfigSource::MemoryPortConfigSource(const QVector<PortConfig>& ports) : m_ports(ports) {}

bool MemoryPortConfigSource::load(QVector<PortConfig>* ports, QString* error) const
{
    Q_UNUSED(error);
    if (ports == nullptr) {
        return false;
    }
    *ports = m_ports;
    return true;
}

}  // namespace front
}  // namespace arp
