#include "arp/front/config_port_source.h"

#include "comm_port_link.h"

#include "arp/config/comm_mount.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/db/database.h"
#include "arp/front/dispatch_forward_config.h"
#include "arp/front/ini_port_config_source.h"
#include "arp/wf/wf_config_loader.h"

#include <cstdint>

namespace arp {
namespace front {

protocol::CommPortLink commPortLinkOf(const acquire::CFGCOMMPORT &row)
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

namespace {

// 装置没有对应的 RTUNITINFO 行时，端口仍装载，只是没有点和双网。
const protocol::DualNetBinding kNoBinding;

// 每个装置挂在哪个端口（snapshot.ports 的下标，-1 为没挂），规则在 arp_config 的 comm_mount.h，与组态工具共用。
QVector<int> unitPortsOf(const config::ConfigSnapshot &snapshot)
{
    QVector<config::PortMount> ports;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        const acquire::CFGCOMMPORT &row = snapshot.ports.at(i).row;
        config::PortMount port;
        port.PORTLOGICID = row.PORTLOGICID;
        port.NODEALIAID = row.NODEALIAID;
        port.SECTID = row.SECTID;
        port.PORTINSECTID = row.PORTINSECTID;
        ports.append(port);
    }
    QVector<int> result;
    for (int i = 0; i < snapshot.units.size(); ++i) {
        const config::ConfigRow<RTUNITINFO> &item = snapshot.units.at(i);
        config::UnitMount unit;
        unit.hasPortLogicId = !item.isNull(QStringLiteral("PORTLOGICID"));
        unit.PORTLOGICID = item.row.PORTLOGICID;
        unit.hasSectId = !item.isNull(QStringLiteral("SECTID"));
        unit.NODEALIAID = item.row.NODEALIAID;
        unit.SECTID = item.row.SECTID;
        unit.hasMainPortInSectId = !item.isNull(QStringLiteral("MAINPORTINSECTID"));
        unit.MAINPORTINSECTID = item.row.MAINPORTINSECTID;
        result.append(config::portIndexOfUnit(unit, ports));
    }
    return result;
}

// 挂在第 portIndex 个端口上的全部装置（RS485 总线、网关等一端口下可挂多台装置）。
QVector<const config::ConfigRow<RTUNITINFO> *> unitsOfPort(const config::ConfigSnapshot &snapshot,
                                                           const QVector<int> &unitPorts,
                                                           int portIndex)
{
    QVector<const config::ConfigRow<RTUNITINFO> *> result;
    for (int i = 0; i < unitPorts.size(); ++i) {
        if (unitPorts.at(i) == portIndex) {
            result.append(&snapshot.units.at(i));
        }
    }
    return result;
}

ControlBinding controlBindingOf(const config::ConfigRow<RTCONTROL> &item, PortKind kind,
                                int deviceAddress)
{
    const RTCONTROL &control = item.row;
    ControlBinding binding;
    binding.ctrlSignalId = control.CTRLSIGNALID;
    binding.deviceAddress = deviceAddress;
    if (kind == PortKind::Iec104) {
        binding.pointId = static_cast<int>(control.CLOSEPOINTID);
        if (control.TRIPPOINTID > 0) {
            binding.tripPointId = static_cast<int>(control.TRIPPOINTID);
        }
        if (control.STOPPOINTID > 0) {
            binding.stopPointId = static_cast<int>(control.STOPPOINTID);
        }
    } else if (kind == PortKind::Iec103) {
        if (control.CLOSEFUN >= 0 && control.CLOSEINF >= 0) {
            binding.pointId = iec103PointKey(control.CLOSEFUN, control.CLOSEINF);
        } else {
            binding.pointId = static_cast<int>(control.CLOSESEQINNODE);
        }
        if (control.TRIPFUN >= 0 && control.TRIPINF >= 0) {
            binding.tripPointId = iec103PointKey(control.TRIPFUN, control.TRIPINF);
        }
        if (control.STOPFUN >= 0 && control.STOPINF >= 0) {
            binding.stopPointId = iec103PointKey(control.STOPFUN, control.STOPINF);
        }
    } else {
        binding.pointId = static_cast<int>(control.CLOSESEQINNODE);
        if (control.TRIPSEQINNODE > 0) {
            binding.tripPointId = static_cast<int>(control.TRIPSEQINNODE);
        }
        if (!item.isNull(QStringLiteral("STOPSEQINNODE")) && control.STOPSEQINNODE > 0) {
            binding.stopPointId = static_cast<int>(control.STOPSEQINNODE);
        }
    }
    return binding;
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

PortConfig portConfigOf(const config::ConfigSnapshot &snapshot, const QVector<int> &unitPorts,
                        int portIndex)
{
    const acquire::CFGCOMMPORT &row = snapshot.ports.at(portIndex).row;
    PortConfig config;
    config.port = commPortLinkOf(row);
    config.kind = portKindOf(row.PORTPROTOCOLID);
    config.deviceName = row.PORTNAME;
    config.binding = kNoBinding;
    // 规约参数先取库里端口的保留信息列（RESINFO 的「键=值」），本机 front.ini 的同名键随后覆盖。
    const QHash<QString, QString> resInfo = config::resInfoValues(row.RESINFO);
    applyIec104Keys(resInfo, &config.iec104);
    // Modbus 应答超时与重发次数：库里没有对应的列，缺省按规约和波特率算，RESINFO 的键覆盖
    // （用户 2026-11-23「修modebus」）。
    config.timeout = modbusTimeoutConfig(config.kind, config.port.serial.PARAASYNBAUD);
    applyModbusTimeoutKeys(resInfo, &config);
    const QVector<const config::ConfigRow<RTUNITINFO> *> units =
        unitsOfPort(snapshot, unitPorts, portIndex);
    if (units.isEmpty()) {
        return config;
    }
    const RTUNITINFO &primary = units.at(0)->row;
    config.binding = bindingOf(primary);
    config.commonAddress = static_cast<int>(primary.COMMADDR);
    config.slaveAddress = static_cast<int>(primary.COMMADDR);

    for (int u = 0; u < units.size(); ++u) {
        const RTUNITINFO &unit = units.at(u)->row;
        const qint64 unitId = unit.UNITID;
        const int unitAddress = static_cast<int>(unit.COMMADDR);
        const QList<const config::ConfigRow<RTANALOG> *> analogs =
            config::analogsOfUnit(snapshot, unitId);
        for (int i = 0; i < analogs.size(); ++i) {
            const RTANALOG &point = analogs.at(i)->row;
            PointBinding pb = pointBindingOf(protocol::RoleAnalog, config.kind, point.POINTID,
                                             point.SEQINNODE, point.FUN, point.INF, point.YCSIGNALID);
            pb.deviceAddress = unitAddress;
            config.points.append(pb);
        }
        const QList<const config::ConfigRow<RTDIGITAL> *> digitals =
            config::digitalsOfUnit(snapshot, unitId);
        for (int i = 0; i < digitals.size(); ++i) {
            const RTDIGITAL &point = digitals.at(i)->row;
            PointBinding pb = pointBindingOf(protocol::RoleDigital, config.kind, point.POINTID,
                                             point.SEQINNODE, point.FUN, point.INF, point.YXSIGNALID);
            pb.deviceAddress = unitAddress;
            config.points.append(pb);
        }
        // 累计量：Modbus/CAN 用 SEQINNODE（为空时退回 POINTID），IEC 104 按 POINTID 绑定。
        const QList<const config::ConfigRow<RTPOWER> *> powers =
            config::powersOfUnit(snapshot, unitId);
        for (int i = 0; i < powers.size(); ++i) {
            const config::ConfigRow<RTPOWER> &item = *powers.at(i);
            const RTPOWER &point = item.row;
            const qint64 seq =
                item.isNull(QStringLiteral("SEQINNODE")) ? point.POINTID : point.SEQINNODE;
            PointBinding pb = pointBindingOf(protocol::RolePower, config.kind, point.POINTID, seq,
                                             0, 0, point.YMSIGNALID);
            pb.deviceAddress = unitAddress;
            config.points.append(pb);
        }
        const QList<const config::ConfigRow<RTCONTROL> *> controls =
            config::controlsOfUnit(snapshot, unitId);
        for (int i = 0; i < controls.size(); ++i) {
            config.controls.append(controlBindingOf(*controls.at(i), config.kind, unitAddress));
        }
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
    QVector<PortConfig> forwards;
    return loadChannels(ports, &forwards, error);
}

bool ConfigPortSource::loadChannels(QVector<PortConfig> *ports, QVector<PortConfig> *forwards,
                                    QString *error) const
{
    if (ports == nullptr || forwards == nullptr) {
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
    // 调度通道挂接的端口是对上的子站，不按采集端口启动。
    QSet<qint64> dispatchPortIds;
    *forwards = dispatchForwardsOf(snapshot, timeoutMs, &dispatchPortIds);
    const QVector<int> unitPorts = unitPortsOf(snapshot);
    QVector<PortConfig> result;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        if (dispatchPortIds.contains(snapshot.ports.at(i).row.PORTID)) {
            continue;
        }
        result.append(portConfigOf(snapshot, unitPorts, i));
        result.last().controlTimeoutMs = timeoutMs;
    }
    *ports = result;
    return true;
}

QStringList ConfigPortSource::watchedTables() const
{
    // arp_config 的 ConfigLoader 还装画面、符号等表，前置不用，改了不必重装。
    static const char* const kTables[] = {
        "CFGCOMMPORT", "CFGSECTION", "RTUNITINFO", "RTANALOG", "RTDIGITAL", "RTCONTROL",
        "RTPOWER", "SYSINFOTABLE", "CFGDIAODU", "CFGDIAODUSIG", "YCDDSCOPEMODEL", "CFGWFRULE",
        "CFGWFLINKDEFINE", "CFGWFEQUIPOPERTERM", "CFGWFDEFAULTOPERTERM", "CFGWFRULEWARNINGTYPE",
        "CFGWFSYSPARAM", "WFHOSTCFG"};
    QStringList tables;
    for (size_t i = 0; i < sizeof(kTables) / sizeof(kTables[0]); ++i) {
        tables << QLatin1String(kTables[i]);
    }
    return tables;
}

bool ConfigPortSource::loadWfTables(wf::WfTables *tables, QString *error) const
{
    arp::db::Database db;
    if (!db.loadFromIni(m_dbIniPath, error) || !db.open(error)) {
        return false;
    }
    return wf::WfConfigLoader().load(db, tables, error);
}

}  // namespace front
}  // namespace arp
