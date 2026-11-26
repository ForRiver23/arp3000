#ifndef ARP_CANVAS_RUNTIME_CATALOG_LOADER_H
#define ARP_CANVAS_RUNTIME_CATALOG_LOADER_H

#include "arp/canvas/export.h"

#include "arp/canvas/sld_binding.h"

#include <QString>

namespace arp {

namespace db { class Database; }

namespace canvas {

/* 从配置库装入运行目录：RTDIGITAL 的点类型与合分位点、RTANALOG 的告警限值、
 * SYMBOLGRPPOLICYINFO 的策略 REMARK，以及 SIGNDATA 中属于 pictureName 且未停用的挂牌标志。 */
ARP_CANVAS_EXPORT bool loadRuntimeCatalog(arp::db::Database &db, const QString &pictureName, RuntimeCatalog *out,
                        QString *error);

/* 运行目录里只有挂牌随画面变：换画面时只按 pictureName 重读 SIGNDATA 里未停用的行，
 * 其余部分沿用启动时装的，不再整库装一遍。 */
ARP_CANVAS_EXPORT bool loadPictureTagMarks(arp::db::Database &db, const QString &pictureName, QList<TagMark> *out,
                         QString *error);

} // namespace canvas
} // namespace arp

#endif
