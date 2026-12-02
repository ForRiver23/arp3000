#ifndef ARP_AGVC_AGVC_STORE_H
#define ARP_AGVC_AGVC_STORE_H

#include "arp/agvc/agvc_types.h"

#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}  // namespace db

namespace agvc {

// 从配置库加载的单个调节对象（AGVCADJUSTOBJ + FILECONF(21/22)）。
struct LoadedObject {
    ObjectPackage package;
    bool agcOn;
    bool avcOn;
    bool debugMode;
    bool hasSnapshot;
    RuntimeSnapshot snapshot;
    qint64 fileCfgInfoId;
    qint64 fileRunStateId;

    LoadedObject()
        : package()
        , agcOn(false)
        , avcOn(false)
        , debugMode(false)
        , hasSnapshot(false)
        , snapshot()
        , fileCfgInfoId(0)
        , fileRunStateId(0)
    {
    }
};

// 当前在线有效挂牌闭锁集（CFGSIGNMODEL.BANTYPE != 0 且 HISSIGNDATA.SIGNONLINE != 0 且 OVERTIME IS NULL）。
struct ActiveSignBlocks {
    QSet<qint64> equipIds;
    QSet<qint64> bayIds;
    QSet<qint64> siteIds;

    bool isBlocked(qint64 equipId, qint64 bayId, qint64 siteId) const
    {
        return (equipId > 0 && equipIds.contains(equipId)) ||
               (bayId > 0 && bayIds.contains(bayId)) ||
               (siteId > 0 && siteIds.contains(siteId));
    }
};

// AGVC/EMS 持久化存储层：严格基于 oracle_structure.sql 既有表（零新表、零新列）：
//   - 读取 SYSINFOTABLE.AGVCON 总开关与 AGVCADJUSTOBJ + FILECONF(FILETYPE=21/22)；
//   - 单事务发布策略包：写 FILECONF(21) + AGVCADJUSTOBJ + HTAGVCFILE(1) + OnlineModifyLog；
//   - 冷启动快照直写 FILECONF(22)（不递增 CFGMODIFYINDEXLOG，避免热重载抖动）；
//   - 按需写入 HTVQCLOG，且仅推进 HTLOCALID.VQCID 单列，不碰其他事件序号列。
class AgvcStore {
public:
    static bool loadSystemAgvcOn(db::Database* db, bool* agvcOn, QString* error);

    static bool loadObjects(db::Database* db, QVector<LoadedObject>* out, QString* error);
    static bool loadObjectById(db::Database* db, qint64 objectId, ObjectPackage* out,
                               QString* error);

    static bool publishPackage(db::Database* db, const ObjectPackage& pkg,
                               const QString& operatorName, qint64* configVersionOut,
                               QString* error);

    static bool saveRuntimeSnapshot(db::Database* db, qint64 objectId,
                                    const RuntimeSnapshot& snap, QString* error);

    static bool updateObjectFlags(db::Database* db, qint64 objectId, bool agcOn, bool avcOn,
                                  bool debugMode, QString* error);

    static bool loadValidationCatalog(db::Database* db, ValidationCatalog* catalog,
                                      QString* error);

    static bool loadActiveSignBlocks(db::Database* db, ActiveSignBlocks* blocks, QString* error);

    static bool appendVqcLogs(db::Database* db, const QVector<VqcLogEntry>& entries,
                              QString* error);
};

}  // namespace agvc
}  // namespace arp

#endif  // ARP_AGVC_AGVC_STORE_H
