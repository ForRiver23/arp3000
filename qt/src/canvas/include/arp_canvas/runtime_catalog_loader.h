#ifndef ARP_CANVAS_RUNTIME_CATALOG_LOADER_H
#define ARP_CANVAS_RUNTIME_CATALOG_LOADER_H

#include "arp_canvas/sld_binding.h"

#include <QString>

namespace arp {

namespace db { class ArpDb; }

namespace canvas {

/* 从配置库装入运行目录：RTDIGITAL 的点类型与合分位点、RTANALOG 的告警限值。
 * SYMBOLGRPPOLICYINFO 的策略和 SIGNDATA 的挂牌点待 L3 装载后再接入，这里暂时为空。 */
bool loadRuntimeCatalog(arp::db::ArpDb &db, RuntimeCatalog *out, QString *error);

} // namespace canvas
} // namespace arp

#endif
