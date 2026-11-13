#include "arp/canvas/runtime_catalog_loader.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
#include "arp/config/config_row.h"
#include "arp/symbols/symbol_tables.h"

namespace arp {
namespace canvas {

namespace {

RuntimeCatalog catalogFromSnapshot(const arp::config::ConfigSnapshot &snapshot,
                                   const QString &pictureName)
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
        catalog.digitalNames.insert(row.row.YXSIGNALID, row.row.YXSIGNALNAME);
        /* ALARMSIGNALTYPE 可空；空值不进告警的三个页签。 */
        if (!row.isNull(QStringLiteral("ALARMSIGNALTYPE"))) {
            catalog.alarmSignalTypeByYx.insert(row.row.YXSIGNALID,
                                               static_cast<int>(row.row.ALARMSIGNALTYPE));
        }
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
            limits.flash = row.row.ALARMFLASHFLAG != 0;
        }
        catalog.analog.insert(row.row.YCSIGNALID, limits);
        catalog.analogNames.insert(row.row.YCSIGNALID, row.row.YCSIGNALNAME);
    }
    /* 策略按 POLID 取 REMARK；多个符号组用同一 POLID 时后读到的覆盖前者（待确认）。 */
    for (int i = 0; i < snapshot.symbolPolicies.size(); ++i) {
        const arp::SYMBOLGRPPOLICYINFO &policy = snapshot.symbolPolicies.at(i).row;
        catalog.remarkByPolicy.insert(policy.POLID, policy.REMARK);
    }
    /* 挂牌：只取本画面的行，NOACTIVE 非零表示已停用。 */
    for (int i = 0; i < snapshot.signs.size(); ++i) {
        const arp::SIGNDATA &sign = snapshot.signs.at(i).row;
        if (sign.PICNAME != pictureName || sign.NOACTIVE != 0) {
            continue;
        }
        TagMark mark;
        mark.x = static_cast<double>(sign.POINTX);
        mark.y = static_cast<double>(sign.POINTY);
        mark.signType = sign.SIGNTYPE;
        mark.text = sign.TEXTNAME;
        catalog.tagMarks.append(mark);
    }
    return catalog;
}

} // namespace

bool loadRuntimeCatalog(arp::db::Database &db, const QString &pictureName, RuntimeCatalog *out,
                        QString *error)
{
    if (out == nullptr) {
        return false;
    }
    arp::config::ConfigLoader loader;
    arp::config::ConfigSnapshot snapshot;
    if (!loader.load(db, &snapshot, error)) {
        return false;
    }
    *out = catalogFromSnapshot(snapshot, pictureName);
    return true;
}

} // namespace canvas
} // namespace arp
