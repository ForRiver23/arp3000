#include "arp/front/config_port_source.h"

#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/db/database.h"

#include <cstdint>

namespace arp {
namespace front {

namespace {

// 装置没有对应的 RTUNITINFO 行时，端口仍装载，只是没有点和双网。
const protocol::DualNetBinding kNoBinding;

protocol::CommPortLink portLinkOf(const acquire::CFGCOMMPORT &row)
{
    protocol::CommPortLink link;
    link.PORTID = row.PORTID;
    link.PORTLOGICID = row.PORTLOGICID;
    link.IFOPENED = static_cast<int>(row.IFOPENED);
    link.PORTUSAGE = static_cast<int>(row.PORTUSAGE);
    link.NODEALIAID = row.NODEALIAID;
    link.SITEID = row.SITEID;
    link.PORTINSECTID = static_cast<int>(row.PORTINSECTID);
    link.SLAVEPORTINSECTID = static_cast<int>(row.SLAVEPORTINSECTID);
    link.MAINSLAVE = static_cast<int>(row.MAINSLAVE);
    link.PORTTYPE = static_cast<int>(row.PORTTYPE);
    link.PORTPROTOCOLID = row.PORTPROTOCOLID;
    link.POLLINGINTV = static_cast<int>(row.POLLINGINTV);
    link.IDLEINTV = static_cast<int>(row.IDLEINTV);
    link.serial.PARAASYNMODE = static_cast<int>(row.PARAASYNMODE);
    link.serial.PARAASYNBAUD = static_cast<int>(row.PARAASYNBAUD);
    link.serial.PARAASYNDATABIT = static_cast<int>(row.PARAASYNDATABIT);
    link.serial.PARAASYNSTOPBIT = static_cast<int>(row.PARAASYNSTOPBIT);
    link.serial.PARAASYNCHECKBIT = static_cast<int>(row.PARAASYNCHECKBIT);
    link.net.PARANETPORT = static_cast<int>(row.PARANETPORT);
    link.net.PARANETADDR = row.PARANETADDR;
    link.net.PARANETADDRB = row.PARANETADDRB;
    link.can.PARACANMODE = static_cast<int>(row.PARACANMODE);
    link.can.PARACANSPEED = static_cast<int>(row.PARACANSPEED);
    return link;
}

const config::ConfigRow<RTUNITINFO> *unitOfPort(const config::ConfigSnapshot &snapshot, qint64 portLogicId)
{
    for (int i = 0; i < snapshot.units.size(); ++i) {
        if (snapshot.units.at(i).row.PORTLOGICID == portLogicId) {
            return &snapshot.units.at(i);
        }
    }
    return nullptr;
}

protocol::DualNetBinding bindingOf(const RTUNITINFO &unit)
{
    protocol::DualNetBinding binding;
    binding.doubleNet = static_cast<int>(unit.DOUBLENET);
    binding.bDoubleNet = static_cast<int>(unit.DOUBLENET);
    binding.aYxId = unit.AYXID;
    binding.bYxId = unit.BYXID;
    binding.aChannelUsingYxId = unit.ACHANNELUSINGYXID;
    binding.bChannelUsingYxId = unit.BCHANNELUSINGYXID;
    binding.portA = static_cast<int>(unit.PORTA);
    binding.portB = static_cast<int>(unit.PORTB);
    return binding;
}

// 点号按规约取：IEC 104 为 POINTID，IEC 103 为 FUN、INF 合成的 iec103PointKey，其余为 SEQINNODE。
PointBinding pointOf(protocol::PointRole role, PortKind kind, qint64 pointId, qint64 seqInNode,
                     qint64 fun, qint64 inf, qint64 signalId)
{
    PointBinding point;
    point.role = role;
    if (kind == PortKind::Iec104) {
        point.pointId = static_cast<int>(pointId);
    } else if (kind == PortKind::Iec103) {
        point.pointId = iec103PointKey(fun, inf);
    } else {
        point.pointId = static_cast<int>(seqInNode);
    }
    point.signalId = signalId;
    return point;
}

PortConfig portConfigOf(const config::ConfigSnapshot &snapshot, const acquire::CFGCOMMPORT &row)
{
    PortConfig config;
    config.port = portLinkOf(row);
    config.kind = portKindOf(row.PORTPROTOCOLID);
    config.deviceName = row.PORTNAME;
    config.binding = kNoBinding;
    const config::ConfigRow<RTUNITINFO> *unit = unitOfPort(snapshot, row.PORTLOGICID);
    if (unit == nullptr) {
        return config;
    }
    config.binding = bindingOf(unit->row);
    config.commonAddress = static_cast<int>(unit->row.COMMADDR);
    config.slaveAddress = static_cast<int>(unit->row.COMMADDR);

    const qint64 unitId = unit->row.UNITID;
    const QList<const config::ConfigRow<RTANALOG> *> analogs = config::analogsOfUnit(snapshot, unitId);
    for (int i = 0; i < analogs.size(); ++i) {
        const RTANALOG &point = analogs.at(i)->row;
        config.points.append(pointOf(protocol::RoleAnalog, config.kind, point.POINTID, point.SEQINNODE,
                                     point.FUN, point.INF, point.YCSIGNALID));
    }
    const QList<const config::ConfigRow<RTDIGITAL> *> digitals = config::digitalsOfUnit(snapshot, unitId);
    for (int i = 0; i < digitals.size(); ++i) {
        const RTDIGITAL &point = digitals.at(i)->row;
        config.points.append(pointOf(protocol::RoleDigital, config.kind, point.POINTID, point.SEQINNODE,
                                     point.FUN, point.INF, point.YXSIGNALID));
    }
    const QList<const config::ConfigRow<RTCONTROL> *> controls = config::controlsOfUnit(snapshot, unitId);
    for (int i = 0; i < controls.size(); ++i) {
        const RTCONTROL &control = controls.at(i)->row;
        ControlBinding binding;
        binding.ctrlSignalId = control.CTRLSIGNALID;
        binding.pointId = static_cast<int>(config.kind == PortKind::Iec104 ? control.CLOSEPOINTID
                                                                           : control.CLOSESEQINNODE);
        config.controls.append(binding);
    }
    return config;
}

}  // namespace

ConfigPortSource::ConfigPortSource(const QString &dbIniPath)
    : m_dbIniPath(dbIniPath)
{
}

bool ConfigPortSource::load(QVector<PortConfig> *ports, QString *error) const
{
    if (ports == nullptr) {
        return false;
    }
    arp::db::Database db;
    if (!db.loadFromIni(m_dbIniPath, error) || !db.open(error)) {
        return false;
    }
    config::ConfigSnapshot snapshot;
    if (!config::ConfigLoader().load(db, &snapshot, error)) {
        return false;
    }
    // 遥控确认超时取自 SYSINFOTABLE.OPERTIMEOUT（秒）；没有系统参数行时用缺省值。
    qint64 seconds = 0;
    const int timeoutMs = config::operateTimeoutSeconds(snapshot, &seconds)
        ? static_cast<int>(seconds * 1000)
        : kDefaultOperTimeoutMs;
    QVector<PortConfig> result;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        result.append(portConfigOf(snapshot, snapshot.ports.at(i).row));
        result.last().controlTimeoutMs = timeoutMs;
    }
    *ports = result;
    return true;
}

}  // namespace front
}  // namespace arp
