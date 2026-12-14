#include "arp/front/memory_port_source.h"

namespace arp {
namespace front {

MemoryPortSource::MemoryPortSource(const QVector<PortConfig>& ports) : m_ports(ports) {}

bool MemoryPortSource::load(QVector<PortConfig>* ports, QString* error) const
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
