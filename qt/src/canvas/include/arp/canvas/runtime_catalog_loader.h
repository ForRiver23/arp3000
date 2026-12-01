#ifndef ARP_CANVAS_RUNTIME_CATALOG_LOADER_H
#define ARP_CANVAS_RUNTIME_CATALOG_LOADER_H

#include "arp/canvas/export.h"

#include "arp/canvas/sld_binding.h"

#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {

namespace db { class Database; }

namespace canvas {

/* 记录级增量修补请求：由 RTMODIFYONLINE(TABLENAME, RECORDID) 汇总而来，仅按主键查询变更行。 */
struct RuntimeCatalogPatch {
    QVector<qint64> digitalIds;
    QVector<qint64> analogIds;
    QVector<qint64> controlIds;
    QVector<qint64> powerIds;
    QVector<qint64> setpointIds;
    QVector<qint64> siteIds;
    QVector<qint64> bayIds;
    QVector<qint64> equipIds;
    bool reloadTagMarks = false;
    bool reloadPolicies = false;
};

/* 从配置库装入运行目录：仅读取运行目录实际用到的表（RTDIGITAL、RTANALOG、RTCONTROL、RTPOWER、
 * ARPSET、STDVALUNIT、CFGSITE、CFGBAY、CFGEQUIP、SYMBOLGRPPOLICYINFO 与本画面挂牌 SIGNDATA）。 */
ARP_CANVAS_EXPORT bool loadRuntimeCatalog(arp::db::Database &db, const QString &pictureName, RuntimeCatalog *out,
                        QString *error);

/* 按主键集合原地修补运行目录（新增/更新/删除均生效）；读库失败时不改动 catalog。 */
ARP_CANVAS_EXPORT bool patchRuntimeCatalog(arp::db::Database &db, const QString &pictureName,
                                           const RuntimeCatalogPatch &patch,
                                           RuntimeCatalog *catalog, QString *error);

/* 运行目录里只有挂牌随画面变：换画面时只按 pictureName 重读 SIGNDATA 里未停用的行，
 * 其余部分沿用启动时装的，不再整库装一遍。 */
ARP_CANVAS_EXPORT bool loadPictureTagMarks(arp::db::Database &db, const QString &pictureName, QList<TagMark> *out,
                         QString *error);

} // namespace canvas
} // namespace arp

#endif
