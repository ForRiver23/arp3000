#include "store_point_catalog.h"
#include "arp/canvas/unit_text.h"

#include "arp/canvas/sld_decision.h"
#include "arp/db/database.h"
#include "arp/studio/studio_store.h"

namespace arp {
namespace canvas {

namespace {

const char kEquip[] = "CFGEQUIP";

qint64 num(const arp::studio::StudioStore *store, const QString &table, int row, const char *column) {
    return store->cell(table, row, QLatin1String(column)).toLongLong();
}

QString text(const arp::studio::StudioStore *store, const QString &table, int row, const char *column) {
    return store->cell(table, row, QLatin1String(column));
}

/* 四遥点表的主键列和名称列。 */
struct PointColumns {
    PointTableKind kind;
    const char *table;
    const char *key;
    const char *name;
};

const PointColumns kPointColumns[] = {
    {PointTableKind::RtAnalog, "RTANALOG", "YCSIGNALID", "YCSIGNALNAME"},
    {PointTableKind::RtDigital, "RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME"},
    {PointTableKind::RtControl, "RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME"},
    {PointTableKind::RtPower, "RTPOWER", "YMSIGNALID", "YMSIGNALNAME"},
    {PointTableKind::ArpSet, "ARPSET", "YSSIGNALID", "YSSIGNALNAME"},
};

const PointColumns *columnsOf(PointTableKind kind) {
    for (size_t i = 0; i < sizeof(kPointColumns) / sizeof(kPointColumns[0]); ++i) {
        if (kPointColumns[i].kind == kind) {
            return &kPointColumns[i];
        }
    }
    return nullptr;
}

int rowOfSignal(const arp::studio::StudioStore *store, PointTableKind kind, qint64 signalId) {
    const PointColumns *c = columnsOf(kind);
    return c == nullptr ? -1
                        : store->findRow(QLatin1String(c->table), QLatin1String(c->key), QString::number(signalId));
}

}  // namespace

bool pointKindOfTable(const QString &table, PointTableKind *kind) {
    for (size_t i = 0; i < sizeof(kPointColumns) / sizeof(kPointColumns[0]); ++i) {
        if (table == QLatin1String(kPointColumns[i].table)) {
            *kind = kPointColumns[i].kind;
            return true;
        }
    }
    return false;
}

StorePointCatalog::StorePointCatalog(const arp::studio::StudioStore *store) : m_store(store) {}

QList<CfgEquipRow> StorePointCatalog::equipRows() const {
    QList<CfgEquipRow> rows;
    const QString table = QLatin1String(kEquip);
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        CfgEquipRow row;
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.EQUIPNAME = text(m_store, table, r, "EQUIPNAME");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPTYPE = num(m_store, table, r, "EQUIPTYPE");
        row.MODEL = text(m_store, table, r, "MODEL");
        row.LINKUNITID = num(m_store, table, r, "LINKUNITID");
        rows.append(row);
    }
    return rows;
}

QList<StdEquipTypeRow> StorePointCatalog::equipTypes() const {
    QList<StdEquipTypeRow> rows;
    const QString table = QStringLiteral("STDEQUIPTYPE");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        StdEquipTypeRow row;
        row.EQUIPTYPEID = num(m_store, table, r, "EQUIPTYPEID");
        row.EQUIPTYPENAME = text(m_store, table, r, "EQUIPTYPENAME");
        rows.append(row);
    }
    return rows;
}

bool StorePointCatalog::lookupSignalByPoint(PointTableKind kind, qint64 equipId, qint64 pointId,
                                            qint64 *signalId, QString *signalName) const {
    const PointColumns *c = columnsOf(kind);
    if (c == nullptr || equipId <= 0 || pointId <= 0) {
        return false;
    }
    const QString table = QLatin1String(c->table);
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        if (num(m_store, table, r, "EQUIPID") != equipId) {
            continue;
        }
        const bool match = kind == PointTableKind::RtControl
                               ? (num(m_store, table, r, "CLOSEPOINTID") == pointId ||
                                  num(m_store, table, r, "TRIPPOINTID") == pointId ||
                                  num(m_store, table, r, "STOPPOINTID") == pointId)
                               : (num(m_store, table, r, "POINTID") == pointId);
        if (match) {
            if (signalId != nullptr) {
                *signalId = num(m_store, table, r, c->key);
            }
            if (signalName != nullptr) {
                *signalName = text(m_store, table, r, c->name);
            }
            return true;
        }
    }
    return false;
}

bool StorePointCatalog::findEquip(qint64 equipId, CfgEquipRow *row) const {
    const QList<CfgEquipRow> rows = equipRows();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).EQUIPID == equipId) {
            if (row != nullptr) {
                *row = rows.at(i);
            }
            return true;
        }
    }
    return false;
}

bool StorePointCatalog::resolveEquipModel(qint64 equipId, qint64 *equipType, QString *model) const {
    CfgEquipRow row;
    if (!findEquip(equipId, &row)) {
        return false;
    }
    if (equipType != nullptr) {
        *equipType = row.EQUIPTYPE;
    }
    if (model != nullptr) {
        *model = row.MODEL;
    }
    return true;
}

bool StorePointCatalog::resolveEquipModelKey(qint64 equipId, EquipModelKey *key) const {
    CfgEquipRow row;
    if (!findEquip(equipId, &row) || key == nullptr) {
        return false;
    }
    key->equipType = row.EQUIPTYPE;
    const QString unitTable = QStringLiteral("RTUNITINFO");
    int unit = row.LINKUNITID > 0
                   ? m_store->findRow(unitTable, QStringLiteral("UNITID"),
                                      QString::number(row.LINKUNITID))
                   : -1;
    if (unit < 0 && equipId > 0) {
        unit = m_store->findRow(unitTable, QStringLiteral("EQUIPID"), QString::number(equipId));
    }
    key->unitModelId = unit < 0 ? 0 : num(m_store, unitTable, unit, "UNITMODELID");
    return key->unitModelId > 0;
}

bool StorePointCatalog::lookupBindingMeta(PointTableKind kind, qint64 signalId, qint64 *equipId,
                                          qint64 *pointId, qint64 *unitId, qint64 *unitModelId) const {
    const PointColumns *c = columnsOf(kind);
    const int row = rowOfSignal(m_store, kind, signalId);
    if (c == nullptr || row < 0) {
        return false;
    }
    const QString table = QLatin1String(c->table);
    if (equipId != nullptr) {
        *equipId = num(m_store, table, row, "EQUIPID");
    }
    if (pointId != nullptr) {
        if (kind == PointTableKind::RtControl) {
            qint64 pid = num(m_store, table, row, "CLOSEPOINTID");
            if (pid <= 0) {
                pid = num(m_store, table, row, "TRIPPOINTID");
            }
            if (pid <= 0) {
                pid = num(m_store, table, row, "STOPPOINTID");
            }
            *pointId = pid;
        } else {
            *pointId = num(m_store, table, row, "POINTID");
        }
    }
    if (unitId != nullptr) {
        *unitId = num(m_store, table, row, "UNITID");
    }
    if (unitModelId != nullptr) {
        *unitModelId = num(m_store, table, row, "UNITMODELID");
    }
    return true;
}

bool StorePointCatalog::findAnalog(qint64 ycSignalId, RtAnalogRow *row) const {
    const QList<RtAnalogRow> rows = analogRows();
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).YCSIGNALID == ycSignalId) {
            if (row != nullptr) {
                *row = rows.at(i);
            }
            return true;
        }
    }
    return false;
}

EquipVoltageMap StorePointCatalog::equipVoltages() const {
    EquipVoltageMap voltages;
    arp::db::Database *database = m_store->database();
    QList<DbRow> rows;
    QString error;
    if (database == nullptr ||
        !database->queryRows(
            QStringLiteral("SELECT \"VOLTAGEID\", \"VOLTAGENAME\" FROM \"STDVOLTAGETYPE\""),
            QList<DbParam>(), &rows, &error)) {
        return voltages;
    }
    QHash<qint64, double> kvById;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() >= 2 && !rows.at(i).at(0).isNull()) {
            kvById.insert(rows.at(i).at(0).toInteger(),
                          parseVoltageName(rows.at(i).at(1).text()));
        }
    }
    const QString table = QLatin1String(kEquip);
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        // VOLTID 可空；空的不当成 0 号电压等级。
        const QString voltId = text(m_store, table, r, "VOLTID");
        const double kv = voltId.isEmpty() ? 0.0 : kvById.value(voltId.toLongLong(), 0.0);
        if (kv > 0.0) {
            voltages.insert(num(m_store, table, r, "EQUIPID"), kv);
        }
    }
    return voltages;
}

QList<HtDayStoreDataRow> StorePointCatalog::dayStoreForLink(qint64 linkId) const {
    Q_UNUSED(linkId);
    return QList<HtDayStoreDataRow>();
}

bool StorePointCatalog::findDayStore(qint64 id, HtDayStoreDataRow *row) const {
    Q_UNUSED(id);
    Q_UNUSED(row);
    return false;
}

QList<RtAnalogRow> StorePointCatalog::analogRows() const {
    QList<RtAnalogRow> rows;
    const QString table = QStringLiteral("RTANALOG");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        RtAnalogRow row;
        row.YCSIGNALID = num(m_store, table, r, "YCSIGNALID");
        row.YCSIGNALNAME = text(m_store, table, r, "YCSIGNALNAME");
        row.SITEID = num(m_store, table, r, "SITEID");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.UNITID = num(m_store, table, r, "UNITID");
        row.UNITMODELID = num(m_store, table, r, "UNITMODELID");
        row.POINTID = num(m_store, table, r, "POINTID");
        row.STOREMODE = num(m_store, table, r, "STOREMODE");
        row.STOREPERIOD = num(m_store, table, r, "STOREPERIOD");
        row.SIGUNITNAMEID = num(m_store, table, r, "SIGUNITNAMEID");
        rows.append(row);
    }
    return rows;
}

QList<RtDigitalRow> StorePointCatalog::digitalRows() const {
    QList<RtDigitalRow> rows;
    const QString table = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        RtDigitalRow row;
        row.YXSIGNALID = num(m_store, table, r, "YXSIGNALID");
        row.YXSIGNALNAME = text(m_store, table, r, "YXSIGNALNAME");
        row.SITEID = num(m_store, table, r, "SITEID");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.UNITID = num(m_store, table, r, "UNITID");
        row.UNITMODELID = num(m_store, table, r, "UNITMODELID");
        row.POINTID = num(m_store, table, r, "POINTID");
        rows.append(row);
    }
    return rows;
}

QList<RtControlRow> StorePointCatalog::controlRows() const {
    QList<RtControlRow> rows;
    const QString table = QStringLiteral("RTCONTROL");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        RtControlRow row;
        row.CTRLSIGNALID = num(m_store, table, r, "CTRLSIGNALID");
        row.CTRLSIGNALNAME = text(m_store, table, r, "CTRLSIGNALNAME");
        row.SITEID = num(m_store, table, r, "SITEID");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.UNITID = num(m_store, table, r, "UNITID");
        row.UNITMODELID = num(m_store, table, r, "UNITMODELID");
        row.CLOSEPOINTID = num(m_store, table, r, "CLOSEPOINTID");
        row.CLOSEDESCRIPTION = text(m_store, table, r, "CLOSEDESCRIPTION");
        row.TRIPDESCRIPTION = text(m_store, table, r, "TRIPDESCRIPTION");
        const QString setting = text(m_store, table, r, "SETTINGVALUE");
        row.hasSettingValue = !setting.isEmpty();
        row.SETTINGVALUE = setting.toDouble();
        rows.append(row);
    }
    return rows;
}

QList<RtPowerRow> StorePointCatalog::powerRows() const {
    QList<RtPowerRow> rows;
    const QString table = QStringLiteral("RTPOWER");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        RtPowerRow row;
        row.YMSIGNALID = num(m_store, table, r, "YMSIGNALID");
        row.YMSIGNALNAME = text(m_store, table, r, "YMSIGNALNAME");
        row.SITEID = num(m_store, table, r, "SITEID");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.UNITID = num(m_store, table, r, "UNITID");
        row.UNITMODELID = num(m_store, table, r, "UNITMODELID");
        row.POINTID = num(m_store, table, r, "POINTID");
        rows.append(row);
    }
    return rows;
}

QList<ArpSetRow> StorePointCatalog::setRows() const {
    QList<ArpSetRow> rows;
    const QString table = QStringLiteral("ARPSET");
    for (int r = 0; r < m_store->rowCount(table); ++r) {
        ArpSetRow row;
        row.YSSIGNALID = num(m_store, table, r, "YSSIGNALID");
        row.YSSIGNALNAME = text(m_store, table, r, "YSSIGNALNAME");
        row.SITEID = num(m_store, table, r, "SITEID");
        row.BAYID = num(m_store, table, r, "BAYID");
        row.EQUIPID = num(m_store, table, r, "EQUIPID");
        row.UNITID = num(m_store, table, r, "UNITID");
        row.UNITMODELID = num(m_store, table, r, "UNITMODELID");
        row.POINTID = num(m_store, table, r, "POINTID");
        rows.append(row);
    }
    return rows;
}

PointIndex StorePointCatalog::pointIndex() const {
    PointIndex index;
    for (size_t i = 0; i < sizeof(kPointColumns) / sizeof(kPointColumns[0]); ++i) {
        const QString table = QLatin1String(kPointColumns[i].table);
        for (int r = 0; r < m_store->rowCount(table); ++r) {
            index.addPoint(kPointColumns[i].kind, num(m_store, table, r, kPointColumns[i].key),
                           num(m_store, table, r, "BAYID"));
        }
    }
    const QString nodeTable = QStringLiteral("RTNODEINFO");
    for (int r = 0; r < m_store->rowCount(nodeTable); ++r) {
        index.addPoint(PointTableKind::NodeStatus, num(m_store, nodeTable, r, "NODEID"), 0);
    }
    const QString unitTable = QStringLiteral("RTUNITINFO");
    for (int r = 0; r < m_store->rowCount(unitTable); ++r) {
        index.addPoint(PointTableKind::UnitStatus, num(m_store, unitTable, r, "UNITID"),
                       num(m_store, unitTable, r, "BAYID"));
    }
    const QString sysTable = QStringLiteral("SYSINFOTABLE");
    for (int r = 0; r < m_store->rowCount(sysTable); ++r) {
        index.addPoint(PointTableKind::SysInfo, num(m_store, sysTable, r, "ID"), 0);
    }
    for (qint64 code = 1; code <= 16; ++code) {
        index.addPoint(PointTableKind::SysInfo, code, 0);
    }
    return index;
}

RuntimeCatalog StorePointCatalog::runtimeCatalog() const {
    RuntimeCatalog catalog;
    const QString digital = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < m_store->rowCount(digital); ++r) {
        const qint64 id = num(m_store, digital, r, "YXSIGNALID");
        DigitalPointInfo info;
        info.pointType = num(m_store, digital, r, "POINTTYPE");
        info.closedPointId = num(m_store, digital, r, "CLOSEPOINTID");
        info.openPointId = num(m_store, digital, r, "OPENPOINTID");
        catalog.digital.insert(id, info);
        SignalPlace place;
        place.siteId = num(m_store, digital, r, "SITEID");
        place.bayId = num(m_store, digital, r, "BAYID");
        catalog.digitalPlaces.insert(id, place);
        const qint64 linkCtrl = num(m_store, digital, r, "LINKCTRLID");
        if (linkCtrl > 0) {
            catalog.linkedControlByYx.insert(id, linkCtrl);
            if (!catalog.linkedDigitalByCtrl.contains(linkCtrl)) {
                catalog.linkedDigitalByCtrl.insert(linkCtrl, id);
            }
        }
        const QString alarmType = text(m_store, digital, r, "ALARMSIGNALTYPE");
        if (!alarmType.isEmpty()) {
            catalog.alarmSignalTypeByYx.insert(id, alarmType.toInt());
        }
    }
    const QString analog = QStringLiteral("RTANALOG");
    for (int r = 0; r < m_store->rowCount(analog); ++r) {
        const qint64 id = num(m_store, analog, r, "YCSIGNALID");
        AnalogLimits limits;
        const QString availText = text(m_store, analog, r, "ALARMAVAILBLE");
        const QString top = text(m_store, analog, r, "ALARMTOP");
        const QString bottom = text(m_store, analog, r, "ALARMBOTTOM");
        if (availText.isEmpty()) {
            limits.hasTop = !top.isEmpty();
            limits.top = top.toDouble();
            limits.hasBottom = !bottom.isEmpty();
            limits.bottom = bottom.toDouble();
        } else {
            const qint64 avail = availText.toLongLong();
            if (avail != 0) {
                limits.hasTop = (avail & 0x01) != 0 && !top.isEmpty();
                limits.top = top.toDouble();
                limits.hasBottom = (avail & 0x02) != 0 && !bottom.isEmpty();
                limits.bottom = bottom.toDouble();
                limits.flash = num(m_store, analog, r, "ALARMFLASHFLAG") != 0;
            }
        }
        catalog.analog.insert(id, limits);
        SignalPlace place;
        place.siteId = num(m_store, analog, r, "SITEID");
        place.bayId = num(m_store, analog, r, "BAYID");
        catalog.analogPlaces.insert(id, place);
        const qint64 linkCtrl = num(m_store, analog, r, "LINKCTRLID");
        if (linkCtrl > 0 && !catalog.linkedAnalogByCtrl.contains(linkCtrl)) {
            catalog.linkedAnalogByCtrl.insert(linkCtrl, id);
        }
    }
    const QString control = QStringLiteral("RTCONTROL");
    for (int r = 0; r < m_store->rowCount(control); ++r) {
        catalog.controlNames.insert(num(m_store, control, r, "CTRLSIGNALID"),
                                    text(m_store, control, r, "CTRLSIGNALNAME"));
    }
    const QString power = QStringLiteral("RTPOWER");
    for (int r = 0; r < m_store->rowCount(power); ++r) {
        catalog.powerNames.insert(num(m_store, power, r, "YMSIGNALID"),
                                  text(m_store, power, r, "YMSIGNALNAME"));
    }
    const QString setTable = QStringLiteral("ARPSET");
    for (int r = 0; r < m_store->rowCount(setTable); ++r) {
        catalog.setNames.insert(num(m_store, setTable, r, "YSSIGNALID"),
                                text(m_store, setTable, r, "YSSIGNALNAME"));
    }
    const QString sites = QStringLiteral("CFGSITE");
    for (int r = 0; r < m_store->rowCount(sites); ++r) {
        catalog.siteNames.insert(num(m_store, sites, r, "SITEID"),
                                 text(m_store, sites, r, "SITENAME"));
    }
    const QString bays = QStringLiteral("CFGBAY");
    for (int r = 0; r < m_store->rowCount(bays); ++r) {
        const qint64 bayId = num(m_store, bays, r, "BAYID");
        catalog.bayNames.insert(bayId, text(m_store, bays, r, "BAYNAME"));
        catalog.siteByBay.insert(bayId, num(m_store, bays, r, "SITEID"));
    }
    const QString equipTable = QLatin1String(kEquip);
    for (int r = 0; r < m_store->rowCount(equipTable); ++r) {
        EquipPlace place;
        place.name = text(m_store, equipTable, r, "EQUIPNAME");
        place.bayId = num(m_store, equipTable, r, "BAYID");
        catalog.equips.insert(num(m_store, equipTable, r, "EQUIPID"), place);
    }
    const QString policies = QStringLiteral("SYMBOLGRPPOLICYINFO");
    for (int r = 0; r < m_store->rowCount(policies); ++r) {
        const qint64 grpId = num(m_store, policies, r, "GRPID");
        const qint64 polId = num(m_store, policies, r, "POLID");
        const QString remark = text(m_store, policies, r, "REMARK");
        catalog.remarkByGroupPolicy.insert(RuntimeCatalog::policyKey(grpId, polId), remark);
        catalog.remarkByPolicy.insert(polId, remark);
    }
    fillNamesAndUnits(&catalog);
    return catalog;
}

/* 预览和编辑画面用的信号描述与单位（RTDIGITAL.YXSIGNALNAME、RTANALOG.YCSIGNALNAME，
 * RTANALOG.SIGUNITNAMEID → STDVALUNIT.VALUNITNAME）：信号表格里描述、单位留空的行按这里显示
 * （用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」）。 */
void StorePointCatalog::fillNamesAndUnits(RuntimeCatalog *catalog) const {
    const QString digital = QStringLiteral("RTDIGITAL");
    for (int r = 0; r < m_store->rowCount(digital); ++r) {
        catalog->digitalNames.insert(num(m_store, digital, r, "YXSIGNALID"),
                                     text(m_store, digital, r, "YXSIGNALNAME"));
    }
    const QString units = QStringLiteral("STDVALUNIT");
    QHash<qint64, QString> unitNames;
    for (int r = 0; r < m_store->rowCount(units); ++r) {
        unitNames.insert(num(m_store, units, r, "VALUNITID"), text(m_store, units, r, "VALUNITNAME"));
    }
    const QString analog = QStringLiteral("RTANALOG");
    for (int r = 0; r < m_store->rowCount(analog); ++r) {
        const qint64 id = num(m_store, analog, r, "YCSIGNALID");
        catalog->analogNames.insert(id, text(m_store, analog, r, "YCSIGNALNAME"));
        const QString unitId = text(m_store, analog, r, "SIGUNITNAMEID");
        const QString unit = unitId.isEmpty() ? QString() : unitNames.value(unitId.toLongLong());
        if (!unit.isEmpty()) {
            catalog->analogUnits.insert(id, displayUnitText(unit));
        }
    }
}

QString StorePointCatalog::signalName(PointTableKind kind, qint64 signalId) const {
    const PointColumns *c = columnsOf(kind);
    const int row = rowOfSignal(m_store, kind, signalId);
    return c == nullptr || row < 0 ? QString() : text(m_store, QLatin1String(c->table), row, c->name);
}

QString StorePointCatalog::analogUnit(qint64 ycSignalId) const {
    const int row = rowOfSignal(m_store, PointTableKind::RtAnalog, ycSignalId);
    if (row < 0) {
        return QString();
    }
    const QString unitId = text(m_store, QStringLiteral("RTANALOG"), row, "SIGUNITNAMEID");
    if (unitId.isEmpty()) {
        return QString();
    }
    const QString units = QStringLiteral("STDVALUNIT");
    const int unitRow = m_store->findRow(units, QStringLiteral("VALUNITID"), unitId);
    return unitRow < 0 ? QString() : text(m_store, units, unitRow, "VALUNITNAME");
}

bool StorePointCatalog::controlType(qint64 ctrlSignalId, qint64 *type) const {
    const int row = rowOfSignal(m_store, PointTableKind::RtControl, ctrlSignalId);
    if (row < 0) {
        return false;
    }
    if (type != nullptr) {
        *type = num(m_store, QStringLiteral("RTCONTROL"), row, "CONTROLTYPE");
    }
    return true;
}

bool StorePointCatalog::pointPlace(PointTableKind kind, qint64 signalId, PointPlace *place) const {
    const int row = rowOfSignal(m_store, kind, signalId);
    const PointColumns *c = columnsOf(kind);
    if (row < 0 || c == nullptr) {
        return false;
    }
    const QString table = QLatin1String(c->table);
    *place = PointPlace();
    place->siteId = num(m_store, table, row, "SITEID");
    place->bayId = num(m_store, table, row, "BAYID");
    place->unitId = num(m_store, table, row, "UNITID");
    place->equipId = num(m_store, table, row, "EQUIPID");
    place->signalName = text(m_store, table, row, c->name);
    const QString site = QStringLiteral("CFGSITE");
    const QString bay = QStringLiteral("CFGBAY");
    const QString unit = QStringLiteral("RTUNITINFO");
    const int siteRow =
        m_store->findRow(site, QStringLiteral("SITEID"), QString::number(place->siteId));
    const int bayRow =
        m_store->findRow(bay, QStringLiteral("BAYID"), QString::number(place->bayId));
    const int unitRow =
        m_store->findRow(unit, QStringLiteral("UNITID"), QString::number(place->unitId));
    const int equipRow = m_store->findRow(QLatin1String(kEquip), QStringLiteral("EQUIPID"),
                                          QString::number(place->equipId));
    place->siteName = siteRow < 0 ? QString() : text(m_store, site, siteRow, "SITENAME");
    place->bayName = bayRow < 0 ? QString() : text(m_store, bay, bayRow, "BAYNAME");
    place->unitName = unitRow < 0 ? QString() : text(m_store, unit, unitRow, "UNITNAME");
    place->equipName =
        equipRow < 0 ? QString() : text(m_store, QLatin1String(kEquip), equipRow, "EQUIPNAME");
    return true;
}

bool StorePointCatalog::equipPlace(qint64 equipId, PointPlace *place) const {
    const QString equip = QLatin1String(kEquip);
    const int row = m_store->findRow(equip, QStringLiteral("EQUIPID"), QString::number(equipId));
    if (row < 0) {
        return false;
    }
    *place = PointPlace();
    place->equipId = equipId;
    place->equipName = text(m_store, equip, row, "EQUIPNAME");
    place->bayId = num(m_store, equip, row, "BAYID");
    const QString bay = QStringLiteral("CFGBAY");
    const int bayRow =
        m_store->findRow(bay, QStringLiteral("BAYID"), QString::number(place->bayId));
    if (bayRow >= 0) {
        place->bayName = text(m_store, bay, bayRow, "BAYNAME");
        place->siteId = num(m_store, bay, bayRow, "SITEID");
        const QString site = QStringLiteral("CFGSITE");
        const int siteRow =
            m_store->findRow(site, QStringLiteral("SITEID"), QString::number(place->siteId));
        place->siteName = siteRow < 0 ? QString() : text(m_store, site, siteRow, "SITENAME");
    }
    return true;
}

}  // namespace canvas
}  // namespace arp
