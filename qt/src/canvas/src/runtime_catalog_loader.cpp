#include "arp_canvas/runtime_catalog_loader.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
#include "arp/config/config_row.h"

namespace arp {
namespace canvas {

namespace {

RuntimeCatalog catalogFromSnapshot(const arp::config::ConfigSnapshot &snapshot)
{
    RuntimeCatalog catalog;
    for (int i = 0; i < snapshot.digitals.size(); ++i) {
        const arp::config::ConfigRow<arp::RTDIGITAL> &row = snapshot.digitals.at(i);
        DigitalPointInfo info;
        info.pointType = row.row.POINTTYPE;
        /* 合位点、分位点可空；空时按 0 处理，即没有配对点。 */
        info.closedPointId = row.isNull(QStringLiteral("CLOSEPOINTID")) ? 0 : row.row.CLOSEPOINTID;
        info.openPointId = row.isNull(QStringLiteral("OPENPOINTID")) ? 0 : row.row.OPENPOINTID;
        catalog.digital.insert(row.row.YXSIGNALID, info);
    }
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const arp::config::ConfigRow<arp::RTANALOG> &row = snapshot.analogs.at(i);
        AnalogLimits limits;
        /* ALARMAVAILBLE 为零表示该测点不告警，不给限值。 */
        if (row.row.ALARMAVAILBLE != 0) {
            limits.hasTop = true;
            limits.top = row.row.ALARMTOP;
            limits.hasBottom = true;
            limits.bottom = row.row.ALARMBOTTOM;
        }
        catalog.analog.insert(row.row.YCSIGNALID, limits);
    }
    return catalog;
}

} // namespace

bool loadRuntimeCatalog(arp::db::ArpDb &db, RuntimeCatalog *out, QString *error)
{
    if (out == nullptr) {
        return false;
    }
    arp::config::ConfigLoader loader;
    arp::config::ConfigSnapshot snapshot;
    if (!loader.load(db, &snapshot, error)) {
        return false;
    }
    *out = catalogFromSnapshot(snapshot);
    return true;
}

} // namespace canvas
} // namespace arp
