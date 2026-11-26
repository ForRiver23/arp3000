#ifndef ARP_DBMODIFY_DBMODIFYSERVER_H
#define ARP_DBMODIFY_DBMODIFYSERVER_H

#include "arp/dbmodify/rows.h"

#include <QMutex>
#include <QSet>

namespace arp {
namespace dbmodify {

// 在线改库的内存日志。不连接数据库。
//
// 一次 commit 分配一个新的 UPDATEDBVERSION，并把它同时写入
// CFGMODIFYINDEXLOG.INDEXID 和 CFGMODIFYLOG.INDEXID。
// 对端用 syncAfter(已有版本) 取增量，再用 applySync 按连续版本号写入自己的内存。
// 当备机与主机版本分叉（如双主期间各自提交过改库）时，可从主机的全量快照（sinceVersion == 0）
// 调用 resetToSnapshot 原子重建本地状态。
class DbModifyServer {
public:
    DbModifyServer();
    DbModifyServer(const DbModifyServer&) = delete;
    DbModifyServer& operator=(const DbModifyServer&) = delete;

    CommitResult commit(const OnlineModifyBatch& batch);
    SyncResult syncAfter(qint64 sinceVersion) const;
    ApplyResult applySync(const VersionSyncSnapshot& snapshot);
    ApplyResult resetToSnapshot(const VersionSyncSnapshot& snapshot);
    qint64 currentVersion() const;

private:
    mutable QMutex m_mutex;
    qint64 m_version;
    qint64 m_nextIndexLogId;
    qint64 m_nextModifyLogId;
    qint64 m_nextOnlineId;
    QVector<CfgModifyIndexLogRow> m_indexLogs;
    QVector<CfgModifyLogRow> m_modifyLogs;
    QVector<RtModifyOnlineRow> m_onlineRows;
    QSet<qint64> m_indexLogIds;
    QSet<qint64> m_modifyLogIds;
    QSet<qint64> m_onlineRowIds;
    QVector<TableModifyTimeRow> m_tableTimes;
    Nullable<DbModifyVersionRow> m_dbVersion;
};

}  // namespace dbmodify
}  // namespace arp

#endif
