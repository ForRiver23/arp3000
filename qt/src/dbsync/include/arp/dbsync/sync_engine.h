#ifndef ARP_DBSYNC_SYNC_ENGINE_H
#define ARP_DBSYNC_SYNC_ENGINE_H

#include "version_channel.h"

#include <QString>
#include <QVector>

namespace arp {
namespace dbsync {

enum SyncDecision {
    kSyncRefused = 0,
    kSyncDeferred = 1,
    kSyncAlreadyAligned = 2,
    kSyncCaughtUp = 3
};

struct RoleDecision {
    bool ok;
    QString reason;
    qint64 primaryNodeId;
    QVector<qint64> standbyNodeIds;

    RoleDecision()
        : ok(false)
        , primaryNodeId(0)
    {
    }
};

struct ChannelEndpoint {
    qint64 nodeId;
    IDbModifyVersionChannel* channel;

    ChannelEndpoint()
        : nodeId(0)
        , channel(nullptr)
    {
    }
};

struct StandbySyncResult {
    qint64 nodeId;
    SyncDecision decision;
    QString reason;
    int copiedIndexCount;
    QVector<qint64> discardedIndexIds;

    StandbySyncResult()
        : nodeId(0)
        , decision(kSyncRefused)
        , copiedIndexCount(0)
    {
    }
};

struct SyncReport {
    SyncDecision decision;
    QString reason;
    qint64 primaryNodeId;
    QVector<StandbySyncResult> standbys;

    SyncReport()
        : decision(kSyncRefused)
        , primaryNodeId(0)
    {
    }
};

// 只读 HOSTSLAVEPROP 与 MAINSLAVESTATUS。双主、无主、无备或无法判定时 ok 为 false，reason 留下原因。
RoleDecision resolveNodeRoles(const QVector<NodeRoleRecord>& nodes);

bool versionChannelsEqual(const VersionChannelSnapshot& left,
                          const VersionChannelSnapshot& right);

// 挂在版本通道上的一次同步。不选举，不访问总线，不写主库通道。
class SyncEngine {
public:
    SyncEngine();

    SyncReport run(const QVector<NodeRoleRecord>& nodes,
                   const QVector<ChannelEndpoint>& endpoints);

    QString lastReason() const;
    const SyncReport& lastReport() const;

private:
    SyncReport m_last;
};

} // namespace dbsync
} // namespace arp

#endif
