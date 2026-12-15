#include "arp/config/config_lookup.h"

namespace arp {
namespace config {

namespace {

/* 第一条该字段等于 value 的行。 */
template <typename Row>
const ConfigRow<Row> *firstWhere(const QList<ConfigRow<Row>> &rows, qint64 Row::*field,
                                 qint64 value) {
    for (int i = 0; i < rows.size(); ++i) {
        if ((rows.at(i).row).*field == value) {
            return &rows.at(i);
        }
    }
    return nullptr;
}

/* 所有该字段等于 value 的行，保持快照里的顺序。 */
template <typename Row>
QList<const ConfigRow<Row> *> listWhere(const QList<ConfigRow<Row>> &rows, qint64 Row::*field,
                                        qint64 value) {
    QList<const ConfigRow<Row> *> matched;
    for (int i = 0; i < rows.size(); ++i) {
        if ((rows.at(i).row).*field == value) {
            matched.append(&rows.at(i));
        }
    }
    return matched;
}

} // namespace

const ConfigRow<arp::CFGSITE> *findSite(const ConfigSnapshot &snapshot, qint64 siteId) {
    return firstWhere(snapshot.sites, &arp::CFGSITE::SITEID, siteId);
}

const ConfigRow<arp::CFGBAY> *findBay(const ConfigSnapshot &snapshot, qint64 bayId) {
    return firstWhere(snapshot.bays, &arp::CFGBAY::BAYID, bayId);
}

const ConfigRow<arp::CFGEQUIP> *findEquip(const ConfigSnapshot &snapshot, qint64 equipId) {
    return firstWhere(snapshot.equips, &arp::CFGEQUIP::EQUIPID, equipId);
}

const ConfigRow<arp::RTUNITINFO> *findUnit(const ConfigSnapshot &snapshot, qint64 unitId) {
    return firstWhere(snapshot.units, &arp::RTUNITINFO::UNITID, unitId);
}

const ConfigRow<arp::CFGUNITMODEL> *findUnitModel(const ConfigSnapshot &snapshot,
                                                  qint64 unitModelId) {
    return firstWhere(snapshot.unitModels, &arp::CFGUNITMODEL::UNITMODELID, unitModelId);
}

const ConfigRow<arp::RTANALOG> *findAnalog(const ConfigSnapshot &snapshot, qint64 ycSignalId) {
    return firstWhere(snapshot.analogs, &arp::RTANALOG::YCSIGNALID, ycSignalId);
}

const ConfigRow<arp::RTDIGITAL> *findDigital(const ConfigSnapshot &snapshot, qint64 yxSignalId) {
    return firstWhere(snapshot.digitals, &arp::RTDIGITAL::YXSIGNALID, yxSignalId);
}

const ConfigRow<arp::RTCONTROL> *findControl(const ConfigSnapshot &snapshot, qint64 ctrlSignalId) {
    return firstWhere(snapshot.controls, &arp::RTCONTROL::CTRLSIGNALID, ctrlSignalId);
}

const ConfigRow<arp::RTPOWER> *findPower(const ConfigSnapshot &snapshot, qint64 ymSignalId) {
    return firstWhere(snapshot.powers, &arp::RTPOWER::YMSIGNALID, ymSignalId);
}

const ConfigRow<arp::ARPSET> *findSetpoint(const ConfigSnapshot &snapshot, qint64 ysSignalId) {
    return firstWhere(snapshot.setpoints, &arp::ARPSET::YSSIGNALID, ysSignalId);
}

const ConfigRow<arp::acquire::CFGCOMMPORT> *findPort(const ConfigSnapshot &snapshot,
                                                     qint64 portId) {
    return firstWhere(snapshot.ports, &arp::acquire::CFGCOMMPORT::PORTID, portId);
}

const ConfigRow<arp::acquire::CFGSECTION> *findSection(const ConfigSnapshot &snapshot,
                                                       qint64 sectId) {
    return firstWhere(snapshot.sections, &arp::acquire::CFGSECTION::SECTID, sectId);
}

const ConfigRow<arp::SYSINFOTABLE> *sysInfoOf(const ConfigSnapshot &snapshot) {
    return snapshot.sysInfo.isEmpty() ? nullptr : &snapshot.sysInfo.at(0);
}

bool operateTimeoutSeconds(const ConfigSnapshot &snapshot, qint64 *seconds) {
    const ConfigRow<arp::SYSINFOTABLE> *info = sysInfoOf(snapshot);
    if (info == nullptr || seconds == nullptr || info->isNull(QStringLiteral("OPERTIMEOUT"))) {
        return false;
    }
    *seconds = info->row.OPERTIMEOUT;
    return true;
}

QList<const ConfigRow<arp::CFGBAY> *> baysOfSite(const ConfigSnapshot &snapshot, qint64 siteId) {
    return listWhere(snapshot.bays, &arp::CFGBAY::SITEID, siteId);
}

QList<const ConfigRow<arp::CFGEQUIP> *> equipsOfBay(const ConfigSnapshot &snapshot, qint64 bayId) {
    return listWhere(snapshot.equips, &arp::CFGEQUIP::BAYID, bayId);
}

QList<const ConfigRow<arp::RTUNITINFO> *> unitsOfSite(const ConfigSnapshot &snapshot,
                                                      qint64 siteId) {
    return listWhere(snapshot.units, &arp::RTUNITINFO::SITEID, siteId);
}

QList<const ConfigRow<arp::RTANALOG> *> analogsOfUnit(const ConfigSnapshot &snapshot,
                                                      qint64 unitId) {
    return listWhere(snapshot.analogs, &arp::RTANALOG::UNITID, unitId);
}

QList<const ConfigRow<arp::RTDIGITAL> *> digitalsOfUnit(const ConfigSnapshot &snapshot,
                                                        qint64 unitId) {
    return listWhere(snapshot.digitals, &arp::RTDIGITAL::UNITID, unitId);
}

QList<const ConfigRow<arp::RTCONTROL> *> controlsOfUnit(const ConfigSnapshot &snapshot,
                                                        qint64 unitId) {
    return listWhere(snapshot.controls, &arp::RTCONTROL::UNITID, unitId);
}

QList<const ConfigRow<arp::RTPOWER> *> powersOfUnit(const ConfigSnapshot &snapshot,
                                                    qint64 unitId) {
    return listWhere(snapshot.powers, &arp::RTPOWER::UNITID, unitId);
}

QList<const ConfigRow<arp::ARPSET> *> setpointsOfUnit(const ConfigSnapshot &snapshot,
                                                      qint64 unitId) {
    return listWhere(snapshot.setpoints, &arp::ARPSET::UNITID, unitId);
}

} // namespace config
} // namespace arp
