#ifndef ARP_STANDBY_MODIFY_LOG_STORE_H
#define ARP_STANDBY_MODIFY_LOG_STORE_H

// 节点的在线改库日志落库（经 arp_db，参数绑定）。只用已有表和列：
//   CFGMODIFYINDEXLOG、CFGMODIFYLOG、RTMODIFYONLINE（按版本追加）、
//   DBMODIFYVERSION、TABLEMODIFYTIME（按行号替换为当前值）。
//
// 启动时把库里的日志装进 dbmodify 的内存日志（DbModifyServer::applySync 从 0 起整段应用，
// 连续性与明细条数按它的规则校验），节点重启后版本不丢。之后内存里比库新的版本由 flush
// 一次写进库：驱动支持事务时整段在一个事务里（失败整段回滚，下次重写），旧驱动逐条自动提交，
// 先删掉库里比已写版本新的残行再写，重写不会重复。
//
// 两个节点共用一个库时，后写的一方发现库里已经有这些版本（RTMODIFYONLINE 的最大
// UPDATEDBVERSION 不小于要写的版本），就只记已写，不重复插入。
//
// 已知限制：组态工具另有直接写 CFGMODIFYINDEXLOG、DBMODIFYVERSION 的做法（不带明细），
// 这样的库装入时校验不过，节点不落库（状态里给出原因），只在内存里同步。两种写法的统一要与
// 组态工具所在分道商定。

#include "arp/db/database.h"
#include "arp/dbmodify/rows.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace dbmodify {
class DbModifyServer;
}

namespace standby {

class ModifyLogStore {
public:
    ModifyLogStore();

    ModifyLogStore(const ModifyLogStore &) = delete;
    ModifyLogStore &operator=(const ModifyLogStore &) = delete;

    // iniPath 为空时不落库。连不上库不算失败：load 之后会重试。连接 db 由节点持有，
    // 与 RTNODEINFO 写回共用（见 node_info_writer.h）。
    void configure(arp::db::Database *db, const QString &iniPath);
    bool enabled() const;
    // 已经装入（或不落库），可以提交在线改库。没装入时提交会与库里已有的版本冲突。
    bool ready() const;

    // 把库里的日志装进内存日志。只在内存日志为空（版本 0）时装；内存里已经有对端同步来的版本时
    // 不再装，直接算装入（之后 flush 按库里已有的最大版本补写）。连不上库返回假，隔一秒可再调。
    bool load(dbmodify::DbModifyServer *server, qint64 nowMs);
    // 把内存里比库新的版本写进库。没有新版本或不落库时直接返回真。失败隔一秒重试。
    bool flush(const dbmodify::DbModifyServer &server, qint64 nowMs);

    qint64 persistedVersion() const;
    qint64 loadedVersion() const;
    int writes() const;
    int failures() const;
    // 最近一次写库的耗时（微秒）。
    qint64 lastFlushUs() const;
    QString lastError() const;

private:
    bool connect(QString *error);
    bool readLog(dbmodify::VersionSyncSnapshot *snapshot, QString *error);
    bool writeVersions(const dbmodify::DbModifyServer &server, qint64 target, QString *error);
    bool currentMaxVersion(qint64 *maxVersion, QString *error);
    void fail(const QString &error, qint64 nowMs);

    QString m_iniPath;
    arp::db::Database *m_db;
    bool m_enabled;
    bool m_loaded;
    // 库里日志与在线改库的记法不一致：不落库。
    bool m_disabled;
    bool m_oracleLike;
    qint64 m_persistedVersion;
    qint64 m_loadedVersion;
    qint64 m_retryAfterMs;
    int m_writes;
    int m_failures;
    qint64 m_lastFlushUs;
    QString m_lastError;
};

}  // namespace standby
}  // namespace arp

#endif
