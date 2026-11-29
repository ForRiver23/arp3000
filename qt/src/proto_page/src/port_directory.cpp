#include "arp/proto_page/port_directory.h"

namespace arp {
namespace proto_page {

void PortTable::setPort(qint64 portId, const PortInfo &info) { m_ports.insert(portId, info); }

void PortTable::clear() { m_ports.clear(); }

int PortTable::size() const { return m_ports.size(); }

bool PortTable::portInfo(qint64 portId, PortInfo *info) const {
    QMap<qint64, PortInfo>::const_iterator it = m_ports.constFind(portId);
    if (it == m_ports.constEnd()) {
        return false;
    }
    *info = it.value();
    return true;
}

QList<qint64> PortTable::portIds() const { return m_ports.keys(); }

}  // namespace proto_page
}  // namespace arp
