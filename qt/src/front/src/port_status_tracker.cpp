#include "arp/front/port_status_tracker.h"

#include "arp/protocol/types.h"

namespace arp {
namespace front {

PortStatusTracker::PortStatusTracker() : m_ports(), m_changed() {}

void PortStatusTracker::addPort(qint64 portId, const QDateTime& now)
{
    if (m_ports.contains(portId)) {
        return;
    }
    proto_debug::PortStatus status;
    status.portId = portId;
    status.link = proto_debug::kPortLinkDown;
    status.downSince = now;
    status.receivedTotal = 0;
    status.sentTotal = 0;
    m_ports.insert(portId, status);
    m_changed.insert(portId);
}

bool PortStatusTracker::noteLinkState(qint64 portId, int linkState, const QDateTime& now)
{
    addPort(portId, now);
    proto_debug::PortStatus& status = m_ports[portId];
    const proto_debug::PortLinkState link = linkState == protocol::LinkStateUp
                                                ? proto_debug::kPortLinkUp
                                                : proto_debug::kPortLinkDown;
    if (link == status.link) {
        return false;
    }
    status.link = link;
    status.downSince = link == proto_debug::kPortLinkDown ? now : QDateTime();
    m_changed.insert(portId);
    return true;
}

void PortStatusTracker::addFrames(qint64 portId, bool sent, int frames)
{
    const QMap<qint64, proto_debug::PortStatus>::iterator it = m_ports.find(portId);
    if (it == m_ports.end() || frames <= 0) {
        return;
    }
    if (sent) {
        it.value().sentTotal += frames;
    } else {
        it.value().receivedTotal += frames;
    }
    m_changed.insert(portId);
}

QVector<proto_debug::PortStatus> PortStatusTracker::takeChanged(const QDateTime& now)
{
    QVector<proto_debug::PortStatus> changed;
    for (QMap<qint64, proto_debug::PortStatus>::iterator it = m_ports.begin();
         it != m_ports.end(); ++it) {
        if (m_changed.contains(it.key())) {
            it.value().time = now;
            changed.append(it.value());
        }
    }
    m_changed.clear();
    return changed;
}

bool PortStatusTracker::status(qint64 portId, proto_debug::PortStatus* status) const
{
    const QMap<qint64, proto_debug::PortStatus>::const_iterator it = m_ports.constFind(portId);
    if (it == m_ports.constEnd()) {
        return false;
    }
    *status = it.value();
    return true;
}

}  // namespace front
}  // namespace arp
