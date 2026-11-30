#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/unit_text.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
#include "arp/config/config_row.h"
#include "arp/db/database.h"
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
        SignalPlace place;
        place.siteId = row.row.SITEID;
        place.bayId = row.row.BAYID;
        catalog.digitalPlaces.insert(row.row.YXSIGNALID, place);
        if (!row.isNull(QStringLiteral("LINKCTRLID")) && row.row.LINKCTRLID > 0) {
            catalog.linkedControlByYx.insert(row.row.YXSIGNALID, row.row.LINKCTRLID);
            if (!catalog.linkedDigitalByCtrl.contains(row.row.LINKCTRLID)) {
                catalog.linkedDigitalByCtrl.insert(row.row.LINKCTRLID, row.row.YXSIGNALID);
            }
        }
        /* ALARMSIGNALTYPE 可空；空值不进告警的三个页签。 */
        if (!row.isNull(QStringLiteral("ALARMSIGNALTYPE"))) {
            catalog.alarmSignalTypeByYx.insert(row.row.YXSIGNALID,
                                               static_cast<int>(row.row.ALARMSIGNALTYPE));
        }
    }
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const arp::config::ConfigRow<arp::RTANALOG> &row = snapshot.analogs.at(i);
        AnalogLimits limits;
        /* ALARMAVAILBLE 为 5 位独立掩码：0x01 越上限、0x02 越下限。 */
        if (row.row.ALARMAVAILBLE != 0) {
            limits.hasTop = (row.row.ALARMAVAILBLE & 0x01) != 0;
            limits.top = row.row.ALARMTOP;
            limits.hasBottom = (row.row.ALARMAVAILBLE & 0x02) != 0;
            limits.bottom = row.row.ALARMBOTTOM;
            limits.flash = row.row.ALARMFLASHFLAG != 0;
        }
        catalog.analog.insert(row.row.YCSIGNALID, limits);
        catalog.analogNames.insert(row.row.YCSIGNALID, row.row.YCSIGNALNAME);
        SignalPlace place;
        place.siteId = row.row.SITEID;
        place.bayId = row.row.BAYID;
        catalog.analogPlaces.insert(row.row.YCSIGNALID, place);
        if (!row.isNull(QStringLiteral("LINKCTRLID")) && row.row.LINKCTRLID > 0 &&
            !catalog.linkedAnalogByCtrl.contains(row.row.LINKCTRLID)) {
            catalog.linkedAnalogByCtrl.insert(row.row.LINKCTRLID, row.row.YCSIGNALID);
        }
    }
    for (int i = 0; i < snapshot.controls.size(); ++i) {
        const arp::RTCONTROL &control = snapshot.controls.at(i).row;
        catalog.controlNames.insert(control.CTRLSIGNALID, control.CTRLSIGNALNAME);
    }
    for (int i = 0; i < snapshot.powers.size(); ++i) {
        const arp::RTPOWER &power = snapshot.powers.at(i).row;
        catalog.powerNames.insert(power.YMSIGNALID, power.YMSIGNALNAME);
    }
    for (int i = 0; i < snapshot.sites.size(); ++i) {
        catalog.siteNames.insert(snapshot.sites.at(i).row.SITEID,
                                 snapshot.sites.at(i).row.SITENAME);
    }
    for (int i = 0; i < snapshot.bays.size(); ++i) {
        const arp::CFGBAY &bay = snapshot.bays.at(i).row;
        catalog.bayNames.insert(bay.BAYID, bay.BAYNAME);
        catalog.siteByBay.insert(bay.BAYID, bay.SITEID);
    }
    for (int i = 0; i < snapshot.equips.size(); ++i) {
        const arp::CFGEQUIP &equip = snapshot.equips.at(i).row;
        EquipPlace place;
        place.name = equip.EQUIPNAME;
        place.bayId = equip.BAYID;
        catalog.equips.insert(equip.EQUIPID, place);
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

/* 两列（编号、名称）的小表整表读进来。读不到时信息卡里只少了这几个名称，不算装入失败。 */
QHash<qint64, QString> readNames(arp::db::Database &db, const QString &sql) {
    QHash<qint64, QString> names;
    QList<DbRow> rows;
    QString error;
    if (!db.queryRows(sql, QList<DbParam>(), &rows, &error)) {
        return names;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2 && !rows.at(i).at(0).isNull()) {
            names.insert(rows.at(i).at(0).toInteger(), rows.at(i).at(1).text());
        }
    }
    return names;
}

/* 配置快照里没有遥设（ARPSET）和量纲（STDVALUNIT），直接读这两张表。 */
void loadExtraNames(arp::db::Database &db, const arp::config::ConfigSnapshot &snapshot,
                    RuntimeCatalog *catalog) {
    catalog->setNames =
        readNames(db, QStringLiteral("SELECT \"YSSIGNALID\", \"YSSIGNALNAME\" FROM \"ARPSET\""));
    const QHash<qint64, QString> units =
        readNames(db, QStringLiteral("SELECT \"VALUNITID\", \"VALUNITNAME\" FROM \"STDVALUNIT\""));
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const arp::RTANALOG &analog = snapshot.analogs.at(i).row;
        const QString unit = units.value(analog.SIGUNITNAMEID);
        if (!unit.isEmpty()) {
            catalog->analogUnits.insert(analog.YCSIGNALID, displayUnitText(unit));
        }
    }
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
    loadExtraNames(db, snapshot, out);
    return true;
}

bool loadPictureTagMarks(arp::db::Database &db, const QString &pictureName, QList<TagMark> *out,
                         QString *error)
{
    if (out == nullptr) {
        return false;
    }
    QList<DbParam> params;
    params.append(DbParam::text(pictureName));
    QList<DbRow> rows;
    if (!db.queryRows(
            QStringLiteral(
                "SELECT \"POINTX\", \"POINTY\", \"SIGNTYPE\", \"TEXTNAME\" FROM \"SIGNDATA\" "
                "WHERE \"PICNAME\" = ? AND \"NOACTIVE\" = 0 ORDER BY \"LOCALID\""),
            params, &rows, error)) {
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        TagMark mark;
        mark.x = row.at(0).isNull() ? 0.0 : row.at(0).text().toDouble();
        mark.y = row.at(1).isNull() ? 0.0 : row.at(1).text().toDouble();
        mark.signType = row.at(2).toInteger();
        mark.text = row.at(3).isNull() ? QString() : row.at(3).text();
        out->append(mark);
    }
    return true;
}

} // namespace canvas
} // namespace arp
