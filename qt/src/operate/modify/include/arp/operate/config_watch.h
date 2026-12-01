#ifndef ARP_OPERATE_CONFIG_WATCH_H
#define ARP_OPERATE_CONFIG_WATCH_H

#include "arp/operate/export.h"

#include <QElapsedTimer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}

namespace operate {

/*
 * 运行中的进程怎样知道配置改了（改库）。
 *
 * 版本号是统一入口每次提交写的版本（CFGMODIFYINDEXLOG 每个版本恰好一行，INDEXID 等于版本号，
 * 见 docs/data/online-modify.md）。实时库宿主 arp_rtdbmng 定时查一次库里最大的版本，变了就写进
 * 实时库段头（RtdbMng::publishConfigVersion）；各进程每轮只读段头（RtdbMng::configStamp），
 * 段头变了才查库：两个版本之间 RTMODIFYONLINE 记下改过哪些表与哪些主键（RECORDID），
 * 与本进程用到的表有交集才重装；单条或小批记录变更可按主键做记录级增量重装，
 * 大批量变更、版本回退或无主键记录时回退全量重装。
 * 每台节点只有宿主定时查库，各进程平时不碰库。
 */

// RTMODIFYONLINE 的单条记录级变更明细。
struct ConfigChangeRecord {
    QString tableName;   // 大写原表名（RTMODIFYONLINE.TABLENAME）
    qint64 recordId = 0; // 主键值（RTMODIFYONLINE.RECORDID；<= 0 表示整表或未知主键）
    int modifyType = 0;  // RTMODIFYONLINE.MODIFYTYPE（1=新增，2=修改，3=删除）
};

// 库里当前的版本：CFGMODIFYINDEXLOG 最大的 INDEXID，没有记录时为 0。
ARP_OPERATE_MODIFY_EXPORT bool readConfigVersion(db::Database *db, qint64 *version, QString *error);

// 版本 (after, upTo] 之间改过的表（RTMODIFYONLINE.TABLENAME，大写原名）。
ARP_OPERATE_MODIFY_EXPORT bool readChangedTables(db::Database *db, qint64 after, qint64 upTo,
                                                 QSet<QString> *tables, QString *error);

// 版本 (after, upTo] 之间改过的记录明细（TABLENAME、RECORDID、MODIFYTYPE），按 ID 升序。
// maxRecords > 0 且明细条数超过该上限时，*overflowed 置真并提前截断（仍返回 true）。
ARP_OPERATE_MODIFY_EXPORT bool readChangedRecords(db::Database *db, qint64 after, qint64 upTo,
                                                  int maxRecords,
                                                  QVector<ConfigChangeRecord> *records,
                                                  bool *overflowed, QString *error);

// 一个进程一个：记下装配置时的版本，段头变了以后判断要不要重装。
class ARP_OPERATE_MODIFY_EXPORT ConfigWatch {
public:
    // tables：本进程装配置用到的表（大写原名）。
    explicit ConfigWatch(const QStringList &tables);

    // 装配置之前调。generation 取段头；version 取库里的版本（readConfigVersion；库里还没有改库记录时是 0）。
    // 读不到库时取段头的版本；段头也还没有版本（generation 为 0）时给 -1，表示不知道。
    // 装的过程中库又改了，段头之后会再变，下一轮还会发现，所以先记版本再装。
    void markLoaded(quint32 generation, qint64 version);

    // 段头的计数和记下的不同（每轮调，不碰库）。
    bool changed(quint32 generation) const;

    // changed 之后调：要重装返回 true，why 写原因（改了哪些表，或为什么全部重装）。
    // 版本没变（宿主刚连上库补发）、改的表与本进程无关：记为已看过，返回 false。
    // 版本后退（库换了、恢复了备份）、装载时不知道版本（-1）：返回 true，全部重装。
    // 查库失败：返回 false 并写 error，之后 kRetryMs 内不再查，免得库连不上时每轮都查。
    bool needsReload(quint32 generation, qint64 version, db::Database *db, QString *why,
                     QString *error);

    // 重装成功后调：记下新的版本（等同 markLoaded）。
    void reloaded(quint32 generation, qint64 version);

    qint64 loadedVersion() const;
    // 最近一次 needsReload 返回真时改到的、本进程用的表（大写原名，升序）；全部重装（版本后退、
    // 装载时不知道版本）时为空。调用方据此只重读受影响的部分。
    QStringList lastChangedTables() const;
    // 最近一次 needsReload 返回真时，本进程关心表的记录级变更明细（按提交顺序）。
    // 全量重装、记录数超上限或含无主键记录时为空。
    QVector<ConfigChangeRecord> lastChangedRecords() const;
    // 最近一次 needsReload 是否满足记录级增量重装条件（全部命中记录均有有效主键且未超上限）。
    bool canIncrementalReload() const;

    static const qint64 kRetryMs = 5000;
    static const int kMaxIncrementalRecords = 512;

private:
    QSet<QString> m_tables;
    quint32 m_generation;
    qint64 m_version;
    QStringList m_lastChanged;
    QVector<ConfigChangeRecord> m_lastRecords;
    bool m_canIncremental;
    QElapsedTimer m_retry;
};

}  // namespace operate
}  // namespace arp

#endif
