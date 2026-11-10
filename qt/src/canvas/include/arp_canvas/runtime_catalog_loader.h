#ifndef ARP_CANVAS_RUNTIME_CATALOG_LOADER_H
#define ARP_CANVAS_RUNTIME_CATALOG_LOADER_H

#include "arp_canvas/sld_binding.h"

#include <QString>

namespace arp {

namespace db { class Database; }

namespace canvas {

/* 从配置库装入运行目录：RTDIGITAL 的点类型与合分位点、RTANALOG 的告警限值、
 * SYMBOLGRPPOLICYINFO 的策略 REMARK，以及 SIGNDATA 中属于 pictureName 且未停用的挂牌标志。 */
bool loadRuntimeCatalog(arp::db::Database &db, const QString &pictureName, RuntimeCatalog *out,
                        QString *error);

} // namespace canvas
} // namespace arp

#endif
