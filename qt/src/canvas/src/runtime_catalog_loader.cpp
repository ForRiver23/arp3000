#include "arp/canvas/runtime_catalog_loader.h"
#include "arp/canvas/unit_text.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_row.h"
#include "arp/db/database.h"
#include "arp/symbols/symbol_tables.h"

#include <QSet>

namespace arp {
namespace canvas {

namespace {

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

void upsertDigitalRow(const arp::config::ConfigRow<arp::RTDIGITAL> &row, RuntimeCatalog *catalog)
{
    const qint64 id = row.row.YXSIGNALID;
    const qint64 oldCtrl = catalog->linkedControlByYx.value(id, 0);
    if (oldCtrl > 0 && catalog->linkedDigitalByCtrl.value(oldCtrl) == id) {
        catalog->linkedDigitalByCtrl.remove(oldCtrl);
    }
    catalog->linkedControlByYx.remove(id);

    DigitalPointInfo info;
    info.pointType = row.row.POINTTYPE;
    /* 合位点、分位点可空；空时按 0 处理，即没有配对点。 */
    info.closedPointId = row.isNull(QStringLiteral("CLOSEPOINTID")) ? 0 : row.row.CLOSEPOINTID;
    info.openPointId = row.isNull(QStringLiteral("OPENPOINTID")) ? 0 : row.row.OPENPOINTID;
    catalog->digital.insert(id, info);
    catalog->digitalNames.insert(id, row.row.YXSIGNALNAME);
    SignalPlace place;
    place.siteId = row.row.SITEID;
    place.bayId = row.row.BAYID;
    catalog->digitalPlaces.insert(id, place);
    if (!row.isNull(QStringLiteral("LINKCTRLID")) && row.row.LINKCTRLID > 0) {
        catalog->linkedControlByYx.insert(id, row.row.LINKCTRLID);
        if (!catalog->linkedDigitalByCtrl.contains(row.row.LINKCTRLID)) {
            catalog->linkedDigitalByCtrl.insert(row.row.LINKCTRLID, id);
        }
    }
    /* ALARMSIGNALTYPE 可空；空值不进告警的三个页签。 */
    if (!row.isNull(QStringLiteral("ALARMSIGNALTYPE"))) {
        catalog->alarmSignalTypeByYx.insert(id, static_cast<int>(row.row.ALARMSIGNALTYPE));
    } else {
        catalog->alarmSignalTypeByYx.remove(id);
    }
}

void removeDigitalId(qint64 id, RuntimeCatalog *catalog)
{
    const qint64 oldCtrl = catalog->linkedControlByYx.take(id);
    if (oldCtrl > 0 && catalog->linkedDigitalByCtrl.value(oldCtrl) == id) {
        catalog->linkedDigitalByCtrl.remove(oldCtrl);
    }
    catalog->digital.remove(id);
    catalog->digitalNames.remove(id);
    catalog->digitalPlaces.remove(id);
    catalog->alarmSignalTypeByYx.remove(id);
}

void upsertAnalogRow(const arp::config::ConfigRow<arp::RTANALOG> &row,
                     const QHash<qint64, QString> &units, RuntimeCatalog *catalog)
{
    const qint64 id = row.row.YCSIGNALID;
    // 若原先有反向遥控映射到本遥测，先清理旧键。
    for (QHash<qint64, qint64>::iterator it = catalog->linkedAnalogByCtrl.begin();
         it != catalog->linkedAnalogByCtrl.end();) {
        if (it.value() == id) {
            it = catalog->linkedAnalogByCtrl.erase(it);
        } else {
            ++it;
        }
    }

    AnalogLimits limits;
    /* ALARMAVAILBLE 为 5 位独立掩码：0x01 越上限、0x02 越下限。 */
    if (row.row.ALARMAVAILBLE != 0) {
        limits.hasTop = (row.row.ALARMAVAILBLE & 0x01) != 0;
        limits.top = row.row.ALARMTOP;
        limits.hasBottom = (row.row.ALARMAVAILBLE & 0x02) != 0;
        limits.bottom = row.row.ALARMBOTTOM;
        limits.flash = row.row.ALARMFLASHFLAG != 0;
    }
    catalog->analog.insert(id, limits);
    catalog->analogNames.insert(id, row.row.YCSIGNALNAME);
    SignalPlace place;
    place.siteId = row.row.SITEID;
    place.bayId = row.row.BAYID;
    catalog->analogPlaces.insert(id, place);
    if (!row.isNull(QStringLiteral("LINKCTRLID")) && row.row.LINKCTRLID > 0 &&
        !catalog->linkedAnalogByCtrl.contains(row.row.LINKCTRLID)) {
        catalog->linkedAnalogByCtrl.insert(row.row.LINKCTRLID, id);
    }
    const QString unit = units.value(row.row.SIGUNITNAMEID);
    if (!unit.isEmpty()) {
        catalog->analogUnits.insert(id, displayUnitText(unit));
    } else {
        catalog->analogUnits.remove(id);
    }
}

void removeAnalogId(qint64 id, RuntimeCatalog *catalog)
{
    for (QHash<qint64, qint64>::iterator it = catalog->linkedAnalogByCtrl.begin();
         it != catalog->linkedAnalogByCtrl.end();) {
        if (it.value() == id) {
            it = catalog->linkedAnalogByCtrl.erase(it);
        } else {
            ++it;
        }
    }
    catalog->analog.remove(id);
    catalog->analogNames.remove(id);
    catalog->analogPlaces.remove(id);
    catalog->analogUnits.remove(id);
}

} // namespace

bool loadRuntimeCatalog(arp::db::Database &db, const QString &pictureName, RuntimeCatalog *out,
                        QString *error)
{
    if (out == nullptr) {
        return false;
    }
    // 仅装载运行目录实际使用的 11 张表，跳过画面/图元 BLOB、61850、通信端口与调度转发等无关表。
    arp::config::ConfigLoader loader;
    RuntimeCatalog catalog;
    const QHash<qint64, QString> units =
        readNames(db, QStringLiteral("SELECT \"VALUNITID\", \"VALUNITNAME\" FROM \"STDVALUNIT\""));
    {
        QList<arp::config::ConfigRow<arp::RTDIGITAL>> digitals;
        if (!loader.loadDigitals(db, &digitals, error)) {
            return false;
        }
        for (int i = 0; i < digitals.size(); ++i) {
            upsertDigitalRow(digitals.at(i), &catalog);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::RTANALOG>> analogs;
        if (!loader.loadAnalogs(db, &analogs, error)) {
            return false;
        }
        for (int i = 0; i < analogs.size(); ++i) {
            upsertAnalogRow(analogs.at(i), units, &catalog);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::RTCONTROL>> controls;
        if (!loader.loadControls(db, &controls, error)) {
            return false;
        }
        for (int i = 0; i < controls.size(); ++i) {
            const arp::RTCONTROL &control = controls.at(i).row;
            catalog.controlNames.insert(control.CTRLSIGNALID, control.CTRLSIGNALNAME);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::RTPOWER>> powers;
        if (!loader.loadPowers(db, &powers, error)) {
            return false;
        }
        for (int i = 0; i < powers.size(); ++i) {
            const arp::RTPOWER &power = powers.at(i).row;
            catalog.powerNames.insert(power.YMSIGNALID, power.YMSIGNALNAME);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::CFGSITE>> sites;
        if (!loader.loadSites(db, &sites, error)) {
            return false;
        }
        for (int i = 0; i < sites.size(); ++i) {
            catalog.siteNames.insert(sites.at(i).row.SITEID, sites.at(i).row.SITENAME);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::CFGBAY>> bays;
        if (!loader.loadBays(db, &bays, error)) {
            return false;
        }
        for (int i = 0; i < bays.size(); ++i) {
            const arp::CFGBAY &bay = bays.at(i).row;
            catalog.bayNames.insert(bay.BAYID, bay.BAYNAME);
            catalog.siteByBay.insert(bay.BAYID, bay.SITEID);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::CFGEQUIP>> equips;
        if (!loader.loadEquips(db, &equips, error)) {
            return false;
        }
        for (int i = 0; i < equips.size(); ++i) {
            const arp::CFGEQUIP &equip = equips.at(i).row;
            EquipPlace place;
            place.name = equip.EQUIPNAME;
            place.bayId = equip.BAYID;
            catalog.equips.insert(equip.EQUIPID, place);
        }
    }
    {
        QList<arp::config::ConfigRow<arp::SYMBOLGRPPOLICYINFO>> policies;
        if (!loader.loadSymbolPolicies(db, &policies, error)) {
            return false;
        }
        for (int i = 0; i < policies.size(); ++i) {
            const arp::SYMBOLGRPPOLICYINFO &policy = policies.at(i).row;
            catalog.remarkByGroupPolicy.insert(
                RuntimeCatalog::policyKey(policy.GRPID, policy.POLID), policy.REMARK);
            catalog.remarkByPolicy.insert(policy.POLID, policy.REMARK);
        }
    }
    if (!pictureName.isEmpty()
        && !loadPictureTagMarks(db, pictureName, &catalog.tagMarks, error)) {
        return false;
    }
    catalog.setNames =
        readNames(db, QStringLiteral("SELECT \"YSSIGNALID\", \"YSSIGNALNAME\" FROM \"ARPSET\""));
    *out = catalog;
    return true;
}

bool patchRuntimeCatalog(arp::db::Database &db, const QString &pictureName,
                         const RuntimeCatalogPatch &patch, RuntimeCatalog *catalog,
                         QString *error)
{
    if (catalog == nullptr) {
        return false;
    }
    arp::config::ConfigLoader loader;
    QList<arp::config::ConfigRow<arp::RTDIGITAL>> digitals;
    if (!patch.digitalIds.isEmpty()
        && !loader.loadDigitalsByIds(db, patch.digitalIds, &digitals, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::RTANALOG>> analogs;
    QHash<qint64, QString> units;
    if (!patch.analogIds.isEmpty()) {
        if (!loader.loadAnalogsByIds(db, patch.analogIds, &analogs, error)) {
            return false;
        }
        units = readNames(db, QStringLiteral(
            "SELECT \"VALUNITID\", \"VALUNITNAME\" FROM \"STDVALUNIT\""));
    }
    QList<arp::config::ConfigRow<arp::RTCONTROL>> controls;
    if (!patch.controlIds.isEmpty()
        && !loader.loadControlsByIds(db, patch.controlIds, &controls, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::RTPOWER>> powers;
    if (!patch.powerIds.isEmpty()
        && !loader.loadPowersByIds(db, patch.powerIds, &powers, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::ARPSET>> setpoints;
    if (!patch.setpointIds.isEmpty()
        && !loader.loadSetpointsByIds(db, patch.setpointIds, &setpoints, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::CFGSITE>> sites;
    if (!patch.siteIds.isEmpty()
        && !loader.loadSitesByIds(db, patch.siteIds, &sites, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::CFGBAY>> bays;
    if (!patch.bayIds.isEmpty()
        && !loader.loadBaysByIds(db, patch.bayIds, &bays, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::CFGEQUIP>> equips;
    if (!patch.equipIds.isEmpty()
        && !loader.loadEquipsByIds(db, patch.equipIds, &equips, error)) {
        return false;
    }
    QList<TagMark> tagMarks;
    if (patch.reloadTagMarks && !pictureName.isEmpty()
        && !loadPictureTagMarks(db, pictureName, &tagMarks, error)) {
        return false;
    }
    QList<arp::config::ConfigRow<arp::SYMBOLGRPPOLICYINFO>> policies;
    if (patch.reloadPolicies && !loader.loadSymbolPolicies(db, &policies, error)) {
        return false;
    }

    // 全部查询成功后再原地修补 catalog。
    if (!patch.digitalIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < digitals.size(); ++i) {
            upsertDigitalRow(digitals.at(i), catalog);
            found.insert(digitals.at(i).row.YXSIGNALID);
        }
        for (int i = 0; i < patch.digitalIds.size(); ++i) {
            if (!found.contains(patch.digitalIds.at(i))) {
                removeDigitalId(patch.digitalIds.at(i), catalog);
            }
        }
    }
    if (!patch.analogIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < analogs.size(); ++i) {
            upsertAnalogRow(analogs.at(i), units, catalog);
            found.insert(analogs.at(i).row.YCSIGNALID);
        }
        for (int i = 0; i < patch.analogIds.size(); ++i) {
            if (!found.contains(patch.analogIds.at(i))) {
                removeAnalogId(patch.analogIds.at(i), catalog);
            }
        }
    }
    if (!patch.controlIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < controls.size(); ++i) {
            const arp::RTCONTROL &row = controls.at(i).row;
            catalog->controlNames.insert(row.CTRLSIGNALID, row.CTRLSIGNALNAME);
            found.insert(row.CTRLSIGNALID);
        }
        for (int i = 0; i < patch.controlIds.size(); ++i) {
            if (!found.contains(patch.controlIds.at(i))) {
                catalog->controlNames.remove(patch.controlIds.at(i));
            }
        }
    }
    if (!patch.powerIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < powers.size(); ++i) {
            const arp::RTPOWER &row = powers.at(i).row;
            catalog->powerNames.insert(row.YMSIGNALID, row.YMSIGNALNAME);
            found.insert(row.YMSIGNALID);
        }
        for (int i = 0; i < patch.powerIds.size(); ++i) {
            if (!found.contains(patch.powerIds.at(i))) {
                catalog->powerNames.remove(patch.powerIds.at(i));
            }
        }
    }
    if (!patch.setpointIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < setpoints.size(); ++i) {
            const arp::ARPSET &row = setpoints.at(i).row;
            catalog->setNames.insert(row.YSSIGNALID, row.YSSIGNALNAME);
            found.insert(row.YSSIGNALID);
        }
        for (int i = 0; i < patch.setpointIds.size(); ++i) {
            if (!found.contains(patch.setpointIds.at(i))) {
                catalog->setNames.remove(patch.setpointIds.at(i));
            }
        }
    }
    if (!patch.siteIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < sites.size(); ++i) {
            const arp::CFGSITE &row = sites.at(i).row;
            catalog->siteNames.insert(row.SITEID, row.SITENAME);
            found.insert(row.SITEID);
        }
        for (int i = 0; i < patch.siteIds.size(); ++i) {
            if (!found.contains(patch.siteIds.at(i))) {
                catalog->siteNames.remove(patch.siteIds.at(i));
            }
        }
    }
    if (!patch.bayIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < bays.size(); ++i) {
            const arp::CFGBAY &row = bays.at(i).row;
            catalog->bayNames.insert(row.BAYID, row.BAYNAME);
            catalog->siteByBay.insert(row.BAYID, row.SITEID);
            found.insert(row.BAYID);
        }
        for (int i = 0; i < patch.bayIds.size(); ++i) {
            if (!found.contains(patch.bayIds.at(i))) {
                catalog->bayNames.remove(patch.bayIds.at(i));
                catalog->siteByBay.remove(patch.bayIds.at(i));
            }
        }
    }
    if (!patch.equipIds.isEmpty()) {
        QSet<qint64> found;
        for (int i = 0; i < equips.size(); ++i) {
            const arp::CFGEQUIP &row = equips.at(i).row;
            EquipPlace place;
            place.name = row.EQUIPNAME;
            place.bayId = row.BAYID;
            catalog->equips.insert(row.EQUIPID, place);
            found.insert(row.EQUIPID);
        }
        for (int i = 0; i < patch.equipIds.size(); ++i) {
            if (!found.contains(patch.equipIds.at(i))) {
                catalog->equips.remove(patch.equipIds.at(i));
            }
        }
    }
    if (patch.reloadTagMarks) {
        catalog->tagMarks = pictureName.isEmpty() ? QList<TagMark>() : tagMarks;
    }
    if (patch.reloadPolicies) {
        catalog->remarkByGroupPolicy.clear();
        catalog->remarkByPolicy.clear();
        for (int i = 0; i < policies.size(); ++i) {
            const arp::SYMBOLGRPPOLICYINFO &policy = policies.at(i).row;
            catalog->remarkByGroupPolicy.insert(
                RuntimeCatalog::policyKey(policy.GRPID, policy.POLID), policy.REMARK);
            catalog->remarkByPolicy.insert(policy.POLID, policy.REMARK);
        }
    }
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
        mark.x = row.at(0).toReal(0.0);
        mark.y = row.at(1).toReal(0.0);
        mark.signType = row.at(2).toInteger();
        mark.text = row.at(3).isNull() ? QString() : row.at(3).text();
        out->append(mark);
    }
    return true;
}

} // namespace canvas
} // namespace arp
