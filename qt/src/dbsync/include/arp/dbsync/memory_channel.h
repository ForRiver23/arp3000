#ifndef ARP_DBSYNC_MEMORY_CHANNEL_H
#define ARP_DBSYNC_MEMORY_CHANNEL_H

#include "version_channel.h"

namespace arp {
namespace dbsync {

// 无库时的版本通道。内容只在内存里，字段仍对应已有列。
class MemoryVersionChannel : public IDbModifyVersionChannel {
public:
    explicit MemoryVersionChannel(qint64 nodeId);

    qint64 nodeId() const;
    int revision() const;

    bool setSnapshot(const VersionChannelSnapshot& snapshot, QString* error);

    VersionChannelSnapshot read() const override;
    bool replaceWith(const VersionChannelSnapshot& primary, QString* error) override;

private:
    qint64 m_nodeId;
    int m_revision;
    VersionChannelSnapshot m_snapshot;
};

} // namespace dbsync
} // namespace arp

#endif
