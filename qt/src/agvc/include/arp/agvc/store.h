#ifndef ARP_AGVC_STORE_H
#define ARP_AGVC_STORE_H

#include "arp/agvc/types.h"

#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {

namespace db {
class Database;
}  // namespace db

namespace agvc {

// 从配置库加载的单个调节对象（主配置源为 AGVCADJUSTOBJ + CFGAGVCPARAM/CFGAGVCVIRTUAL/CFGAGVCUNIT，
// 未迁移对象兼容回退 FILECONF(21)；运行态冷启动快照来自 FILECONF(22)）。
struct LoadedObject {
    ObjectPackage package;
    bool agcOn;
    bool avcOn;
    bool debugMode;
    bool hasSnapshot;
    bool loadedFromRelational;
    RuntimeSnapshot snapshot;
    qint64 fileCfgInfoId;
    qint64 fileRunStateId;

    LoadedObject()
        : package()
        , agcOn(false)
        , avcOn(false)
        , debugMode(false)
        , hasSnapshot(false)
        , loadedFromRelational(false)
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
    QHash<qint64, qint64> equipToBay;
    QHash<qint64, qint64> bayToSite;

    bool isBlocked(qint64 equipId, qint64 bayId, qint64 siteId) const
    {
        const qint64 dbBayId = (equipId > 0) ? equipToBay.value(equipId, 0) : 0;
        const qint64 effBayId = (bayId > 0) ? bayId : dbBayId;
        const qint64 dbSiteFromEffBay =
            (effBayId > 0) ? bayToSite.value(effBayId, 0) : 0;
        const qint64 dbSiteFromDbBay =
            (dbBayId > 0) ? bayToSite.value(dbBayId, 0) : 0;
        const qint64 effSiteId =
            (siteId > 0) ? siteId
                         : (dbSiteFromEffBay > 0 ? dbSiteFromEffBay : dbSiteFromDbBay);
        return (equipId > 0 && equipIds.contains(equipId)) ||
               (effBayId > 0 && bayIds.contains(effBayId)) ||
               (dbBayId > 0 && bayIds.contains(dbBayId)) ||
               (effSiteId > 0 && siteIds.contains(effSiteId)) ||
               (dbSiteFromEffBay > 0 && siteIds.contains(dbSiteFromEffBay)) ||
               (dbSiteFromDbBay > 0 && siteIds.contains(dbSiteFromDbBay));
    }
};

// AGVC/EMS 持久化存储层（豁免零新表，关系配置表为主库）：
//   - 读取 SYSINFOTABLE.AGVCON 总开关与 AGVCADJUSTOBJ + CFGAGVCPARAM/CFGAGVCVIRTUAL/CFGAGVCUNIT；
//     未迁移至关系表的既有对象兼容回退读取 FILECONF(21)；
//   - 单事务发布策略包：写 AGVCADJUSTOBJ + CFGAGVCPARAM + CFGAGVCVIRTUAL + CFGAGVCUNIT
//     + FILECONF(21) 同步镜像 + HTAGVCFILE(1) 归档快照 + OnlineModifyLog；
//   - 在线单参数更新与单机组维护（updateParamField / upsertUnit / deleteUnit）：
//     静态校验通过后单事务直写关系表并提交 OnlineModifyLog，驱动热重载、无需重启；
//   - 冷启动快照直写 FILECONF(22)（不递增 CFGMODIFYINDEXLOG，避免热重载抖动）；
//   - 按需写入 HTVQCLOG，且仅推进 HTLOCALID.VQCID 单列，不碰其他事件序号列。
class Store {
public:
    static bool loadSystemAgvcOn(db::Database* db, bool* agvcOn, QString* error);

    static bool loadObjects(db::Database* db, QVector<LoadedObject>* out, QString* error);
    static bool loadObjectById(db::Database* db, qint64 objectId, ObjectPackage* out,
                               QString* error);
    static bool loadLegacyPackageByFileId(db::Database* db, qint64 objectId, qint64 fileCfgInfoId,
                                          ObjectPackage* out, QString* error);

    static bool publishPackage(db::Database* db, const ObjectPackage& pkg,
                               const QString& operatorName, qint64* configVersionOut,
                               QString* error);

    static bool updateParamField(db::Database* db, qint64 objectId, const QString& fieldKey,
                                 const QString& valueText, const QString& operatorName,
                                 qint64* configVersionOut, QString* error);

    static bool upsertUnit(db::Database* db, qint64 objectId, const UnitConfig& unit,
                           const QString& operatorName, qint64* configVersionOut, QString* error);

    static bool deleteUnit(db::Database* db, qint64 objectId, qint64 unitId,
                           const QString& operatorName, qint64* configVersionOut, QString* error);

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

#endif  // ARP_AGVC_STORE_H
