#include "arp/dbsync/memory_channel.h"

namespace arp {
namespace dbsync {

MemoryVersionChannel::MemoryVersionChannel(qint64 nodeId)
    : m_nodeId(nodeId)
    , m_revision(0)
{
}

qint64 MemoryVersionChannel::nodeId() const
{
    return m_nodeId;
}

int MemoryVersionChannel::revision() const
{
    return m_revision;
}

bool MemoryVersionChannel::setSnapshot(const VersionChannelSnapshot& snapshot, QString* error)
{
    return replaceWith(snapshot, error);
}

VersionChannelSnapshot MemoryVersionChannel::read() const
{
    return m_snapshot;
}

bool MemoryVersionChannel::replaceWith(const VersionChannelSnapshot& primary, QString* error)
{
    const QString problem = validateVersionChannel(primary);
    if (!problem.isEmpty()) {
        if (error != nullptr) {
            *error = problem;
        }
        return false;
    }
    m_snapshot = primary;
    ++m_revision;
    if (error != nullptr) {
        *error = QString();
    }
    return true;
}

} // namespace dbsync
} // namespace arp
