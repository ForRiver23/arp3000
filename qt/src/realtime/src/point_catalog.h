#ifndef ARP_REALTIME_POINT_CATALOG_H
#define ARP_REALTIME_POINT_CATALOG_H

#include "arp/realtime/memory_store.h"

#include <QString>
#include <QtGlobal>

#include <limits>

namespace arp {

namespace db {
class Database;
}

namespace realtime {

// 越限记录页保留的条数：装入时取最新的这么多条，之后读到新记录就丢掉最旧的。
const int kBreakLimitKeep = 500;

// 实时数据窗口的点表目录：五张点表（遥测、遥信、遥脉、遥控、计算量）和名称字典。
// tables 按 TableKind 的值放，越限记录那一格不用（越限记录不是目录，另由 loadBreakLimits 读）。
struct PointCatalog {
    StoreNames names;
    TableRows tables[6];
    CommissioningCatalog commissioning;
};

// 从配置库装入点表目录。点表经 arp_config 装载（RTANALOG、RTDIGITAL、RTPOWER、RTCONTROL、
// RTCALCULATION），名称取 CFGSITE、CFGBAY、RTUNITINFO、STDVALUNIT。每行的列按 column_spec
// 的显示顺序排，库里是 NULL 的列取 MemoryStore::blankRow 的缺省值。
// 失败时返回假，error 先写读不出来的是哪一类，再写数据库给的原因。
bool loadPointCatalog(db::Database &db, PointCatalog *out, QString *error);

// 越限记录（HTBREAKLIMITLOG）。LOCALID 大于 afterLocalId 的记录，最新的在前，最多 limit 条。
// 要全表最新的 limit 条时 afterLocalId 给 kNoBreakLimit。
const qint64 kNoBreakLimit = std::numeric_limits<qint64>::min();
bool loadBreakLimits(db::Database &db, qint64 afterLocalId, int limit, TableRows *out,
                     QString *error);

// 把目录写进存储：先换名称，再逐张换五张点表（每张发一次整表重置）。
void applyPointCatalog(const PointCatalog &catalog, MemoryStore *store);

} // namespace realtime
} // namespace arp

#endif // ARP_REALTIME_POINT_CATALOG_H
