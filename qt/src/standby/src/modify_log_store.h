#ifndef ARP_STANDBY_MODIFY_LOG_STORE_H
#define ARP_STANDBY_MODIFY_LOG_STORE_H

// 节点的在线改库日志落库（经 arp_db，参数绑定）。只用已有表和列：
//   CFGMODIFYINDEXLOG、CFGMODIFYLOG、RTMODIFYONLINE（按版本追加）、
//   DBMODIFYVERSION、TABLEMODIFYTIME（按行号替换为当前值）。
//
// 启动时把库里的日志装进 dbmodify 的内存日志（ModifyServer::applySync 从 0 起整段应用，
// 连续性与明细条数按它的规则校验），节点重启后版本不丢。之后内存里比库新的版本由 flush
// 一次写进库：驱动支持事务时整段在一个事务里（失败整段回滚，下次重写），旧驱动逐条自动提交，
// 先删掉库里比已写版本新的残行再写，重写不会重复。
//
// 两个节点共用一个库时，后写的一方发现库里已经有这些版本（RTMODIFYONLINE 的最大
// UPDATEDBVERSION 不小于要写的版本），就只记已写，不重复插入。
//
// 运行中组态工具经统一提交入口（arp_operate_modify，docs/data/online-modify.md）直接写进库的新版本，
// 由 poll 每秒读一次库里的最大 UPDATEDBVERSION，比内存新就读出这一段增量（上界取先读到的最大版本，
// 工具在读的过程中又提交的下一版留到下一次），按 applySync 装进内存日志，之后经节点的改库同步给对端。
//
// 已知限制：
// - 同步的是改库日志；CFGMODIFYLOG 的 CONTENTBEFORE/CONTENTAFTER 格式未定（入口现在写 NULL），
//   对端只知道哪张表哪一行改了，不能照着内容改自己的配置表。
// - 节点自己提交（自检的节点命令）与工具的提交之间最多差一个读库周期：这段时间里两边各自编了同一个
//   版本号时，后写库的一方按「库里已有」只记已写，两个版本内容不同只能由版本通道核对发现。
// - 入口以外直接改版本表、不带明细的库装入时校验不过，节点不落库（状态里给出原因），只在内存里同步。

#include "arp/db/database.h"
#include "arp/dbmodify/rows.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace dbmodify {
class ModifyServer;
}

namespace standby {

class ModifyLogStore {
public:
    enum class FlushOutcome {
        NoOp,
        Written,
        RetryLater,
        ConflictNeedRewrite
    };

    ModifyLogStore();

    ModifyLogStore(const ModifyLogStore &) = delete;
    ModifyLogStore &operator=(const ModifyLogStore &) = delete;

    // iniPath 为空时不落库。连不上库不算失败：load 之后会重试。连接 db 由节点持有，
    // 与 RTNODEINFO 写回共用（见 node_info_writer.h）。
    void configure(arp::db::Database *db, const QString &iniPath);
    bool enabled() const;
    // 已经装入（或不落库），可以提交在线改库。没装入时提交会与库里已有的版本冲突。
    bool ready() const;

    // 无锁快照读写接口（供工作线程在不持 m_modifyStateMutex 期间执行阻塞数据库 I/O）：
    // 1) 启动初装：读出库内已有全量改库日志，由调用方在持锁后并入共享 ModifyServer，并回调 markLoad*。
    bool readInitialSnapshot(qint64 nowMs, dbmodify::VersionSyncSnapshot *snapshot, bool *hasData);
    void markLoadApplied(qint64 loadedVersion, qint64 persistedVersion);
    void markLoadDisabled(const QString &error);
    // 2) 增量落库：写 delta (sinceVersion, currentVersion]；若库里已有同版号但内容不同的冲突或版本缺口，
    //    返回 ConflictNeedRewrite，由调用方提取权威全量快照走 rewriteSnapshot 原子覆写。
    FlushOutcome flushDelta(const dbmodify::VersionSyncSnapshot &delta, qint64 nowMs);
    // 3) 权威全量原子覆写：单事务清空 5 张改库日志表并按 full (sinceVersion == 0) 重写。
    //    用于备机 resetToSnapshot() 恢复或并发同版号冲突裁决后把权威内存态落盘。
    bool rewriteSnapshot(const dbmodify::VersionSyncSnapshot &full, qint64 nowMs);
    // 4) 运行期读库新版本：仅做只读查询，由调用方在持锁下原子校验状态代次后再应用并回调 noteRuntimePoll*。
    //    forceImmediate 为真时跳过周期节流（用于主机收到对端超前版本或重建请求前立即核实共享中心库）；
    //    queriedDb 仅在成功查完数据库最新版本（及增量日志）后置真。
    bool readNewVersions(qint64 currentVersion, qint64 nowMs,
                         dbmodify::VersionSyncSnapshot *snapshot, bool *hasNew,
                         bool forceImmediate = false, bool *queriedDb = nullptr);
    void noteRuntimePollApplied(qint64 version);
    void noteRuntimePollFailed(const QString &error, qint64 nowMs);

    // 比较两段相同区间的改库日志内容是否一致（日期按秒级比较，兼容数据库文本存储精度）。
    static bool snapshotsMatch(const dbmodify::VersionSyncSnapshot &left,
                               const dbmodify::VersionSyncSnapshot &right);

    // 兼容单线程直调接口。
    bool load(dbmodify::ModifyServer *server, qint64 nowMs);
    bool flush(const dbmodify::ModifyServer &server, qint64 nowMs);
    bool poll(dbmodify::ModifyServer *server, qint64 nowMs);

    qint64 persistedVersion() const;
    // 从库里装入的最高版本（启动时装回的，或运行中 poll 装入的）。
    qint64 loadedVersion() const;
    // 运行中从库里装入新版本的次数。
    int runtimeLoads() const;
    int writes() const;
    int failures() const;
    // 最近一次写库的耗时（微秒）。
    qint64 lastFlushUs() const;
    QString lastError() const;

private:
    bool connect(QString *error);
    // 读库里版本在 (sinceVersion, untilVersion] 的日志与当前值两表。
    bool readLog(qint64 sinceVersion, qint64 untilVersion,
                 dbmodify::VersionSyncSnapshot *snapshot, QString *error);
    bool writeSnapshotRows(const dbmodify::VersionSyncSnapshot &snapshot, QString *error);
    bool writeVersions(const dbmodify::ModifyServer &server, qint64 target, QString *error);
    bool currentMaxVersion(qint64 *maxVersion, QString *error);
    void fail(const QString &error, qint64 nowMs);

    QString m_iniPath;
    arp::db::Database *m_db;
    bool m_enabled;
    bool m_loaded;
    // 库里日志与在线改库的记法不一致：不落库。
    bool m_disabled;
    db::SqlDialect m_dialect;  // 连上之后按驱动定
    qint64 m_persistedVersion;
    qint64 m_loadedVersion;
    int m_runtimeLoads;
    qint64 m_nextPollMs;
    qint64 m_retryAfterMs;
    int m_writes;
    int m_failures;
    qint64 m_lastFlushUs;
    QString m_lastError;
};

}  // namespace standby
}  // namespace arp

#endif
