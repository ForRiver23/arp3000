#include "arp/front/dispatch_forward_config.h"

#include "comm_port_link.h"

#include "arp/config/comm_mount.h"
#include "arp/config/config_snapshot.h"
#include "arp/front/dispatch_convention.h"
#include "arp/front/front_log.h"
#include "arp/front/ini_port_source.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QHash>
#include <QtCore/QPair>

#include <cstddef>

namespace arp {
namespace front {

namespace {

// (UNITID, 节点内序号)：转发表的 (UNITID, CHANNELID) 对到点表的这一对。
typedef QPair<qint64, qint64> ChannelKey;

// 点表按 (UNITID, 节点内序号) 建的索引：遥测、遥信、遥脉用 SEQINNODE，遥控用 CLOSESEQINNODE。
// SEQINNODE 为空的行不进索引；同一个键有多行时取主键最小的一行（快照按主键升序）。
struct PointIndex {
    QHash<ChannelKey, const RTANALOG*> analogs;
    QHash<ChannelKey, qint64> digitals;
    QHash<ChannelKey, qint64> powers;
    QHash<ChannelKey, qint64> controls;
    QHash<ChannelKey, qint64> setpoints;
    QHash<qint64, const RTANALOG*> analogByCtrlId;
    QHash<qint64, const RTANALOG*> analogByYsId;
    // 遥测属性名（YCDDSCOPEMODEL.YCPROPERTYNAME）到调度满度值 DDSCOPE。
    QHash<QString, double> scopeModels;
};

enum class TargetKind { None, Analog, Digital, Power, Control, Setpoint };

// 转发表一行对到的实时库点。
struct Target {
    TargetKind kind;
    qint64 signalId;
    const RTANALOG* analog;

    Target() : kind(TargetKind::None), signalId(0), analog(nullptr)
    {
    }
};

template <typename Row>
void insertKey(QHash<ChannelKey, qint64>* index, const config::ConfigRow<Row>& item, qint64 seq,
               const char* seqColumn, qint64 signalId)
{
    if (item.isNull(QString::fromLatin1(seqColumn))) {
        return;
    }
    const ChannelKey key(item.row.UNITID, seq);
    if (!index->contains(key)) {
        index->insert(key, signalId);
    }
}

PointIndex indexOf(const config::ConfigSnapshot& snapshot)
{
    PointIndex index;
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const config::ConfigRow<RTANALOG>& item = snapshot.analogs.at(i);
        const ChannelKey key(item.row.UNITID, item.row.SEQINNODE);
        if (!item.isNull(QStringLiteral("SEQINNODE")) && !index.analogs.contains(key)) {
            index.analogs.insert(key, &item.row);
        }
        if (item.row.LINKCTRLID > 0 && !index.analogByCtrlId.contains(item.row.LINKCTRLID)) {
            index.analogByCtrlId.insert(item.row.LINKCTRLID, &item.row);
        }
        if (item.row.LINKYSID > 0 && !index.analogByYsId.contains(item.row.LINKYSID)) {
            index.analogByYsId.insert(item.row.LINKYSID, &item.row);
        }
    }
    for (int i = 0; i < snapshot.digitals.size(); ++i) {
        const config::ConfigRow<RTDIGITAL>& item = snapshot.digitals.at(i);
        insertKey(&index.digitals, item, item.row.SEQINNODE, "SEQINNODE", item.row.YXSIGNALID);
    }
    for (int i = 0; i < snapshot.powers.size(); ++i) {
        const config::ConfigRow<RTPOWER>& item = snapshot.powers.at(i);
        insertKey(&index.powers, item, item.row.SEQINNODE, "SEQINNODE", item.row.YMSIGNALID);
    }
    for (int i = 0; i < snapshot.controls.size(); ++i) {
        const config::ConfigRow<RTCONTROL>& item = snapshot.controls.at(i);
        insertKey(&index.controls, item, item.row.CLOSESEQINNODE, "CLOSESEQINNODE",
                  item.row.CTRLSIGNALID);
    }
    for (int i = 0; i < snapshot.setpoints.size(); ++i) {
        const config::ConfigRow<ARPSET>& item = snapshot.setpoints.at(i);
        insertKey(&index.setpoints, item, item.row.SEQINNODE, "SEQINNODE", item.row.YSSIGNALID);
    }
    for (int i = 0; i < snapshot.dispatchScopeModels.size(); ++i) {
        const acquire::YCDDSCOPEMODEL& model = snapshot.dispatchScopeModels.at(i).row;
        const QString name = model.YCPROPERTYNAME.trimmed();
        if (!name.isEmpty() && !index.scopeModels.contains(name)) {
            index.scopeModels.insert(name, static_cast<double>(model.DDSCOPE));
        }
    }
    return index;
}

TargetKind declaredKindOf(qint64 sigType)
{
    switch (sigType) {
        case kDispatchSigTypeAnalog:
            return TargetKind::Analog;
        case kDispatchSigTypeDigital:
            return TargetKind::Digital;
        case kDispatchSigTypePower:
            return TargetKind::Power;
        case kDispatchSigTypeControl:
            return TargetKind::Control;
        case kDispatchSigTypeSetpoint:
            return TargetKind::Setpoint;
        default:
            return TargetKind::None;
    }
}

Target targetIn(const PointIndex& index, TargetKind kind, const ChannelKey& key)
{
    Target target;
    const QHash<ChannelKey, qint64>* table = nullptr;
    if (kind == TargetKind::Analog) {
        target.analog = index.analogs.value(key, nullptr);
        if (target.analog != nullptr) {
            target.kind = kind;
            target.signalId = target.analog->YCSIGNALID;
        }
        return target;
    }
    if (kind == TargetKind::Digital) {
        table = &index.digitals;
    } else if (kind == TargetKind::Power) {
        table = &index.powers;
    } else if (kind == TargetKind::Control) {
        table = &index.controls;
    } else if (kind == TargetKind::Setpoint) {
        table = &index.setpoints;
    }
    if (table != nullptr && table->contains(key)) {
        target.kind = kind;
        target.signalId = table->value(key);
        if (kind == TargetKind::Control) {
            target.analog = index.analogByCtrlId.value(target.signalId, nullptr);
        } else if (kind == TargetKind::Setpoint) {
            target.analog = index.analogByYsId.value(target.signalId, nullptr);
        }
    }
    return target;
}

// SIGTYPE 认识时只在对应的表里找；不认识时在五张表里找，恰好一张表有才算数。
// ambiguous 报告不止一张表有。
Target resolveTarget(const PointIndex& index, const acquire::CFGDIAODUSIG& row, bool* ambiguous)
{
    *ambiguous = false;
    const ChannelKey key(row.UNITID, row.CHANNELID);
    const TargetKind declared = declaredKindOf(row.SIGTYPE);
    if (declared != TargetKind::None) {
        return targetIn(index, declared, key);
    }
    const TargetKind kinds[] = {TargetKind::Analog, TargetKind::Digital, TargetKind::Power,
                                TargetKind::Control, TargetKind::Setpoint};
    Target found;
    for (std::size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); ++i) {
        const Target candidate = targetIn(index, kinds[i], key);
        if (candidate.kind == TargetKind::None) {
            continue;
        }
        if (found.kind != TargetKind::None) {
            *ambiguous = true;
            return Target();
        }
        found = candidate;
    }
    return found;
}

// 主机转发通道（CFGHOST）挂接的监控口：同节点、同板卡（SECTID 非空且非 0 时匹配）、
// 板内序号等于 MASTERPORTINSECTID，且端口用途为监控（PORTUSAGE 为 0 或未填）。找不到或不唯一返回空。
const config::ConfigRow<acquire::CFGCOMMPORT>* hostPortOf(
    const config::ConfigSnapshot& snapshot, const config::ConfigRow<acquire::CFGHOST>& host)
{
    const acquire::CFGHOST& row = host.row;
    if (host.isNull(QStringLiteral("MASTERPORTINSECTID")) || row.MASTERPORTINSECTID <= 0) {
        return nullptr;
    }
    const bool anyNode = host.isNull(QStringLiteral("NODEALIAID"));
    const bool anySection = host.isNull(QStringLiteral("SECTID")) || row.SECTID == 0;
    const config::ConfigRow<acquire::CFGCOMMPORT>* found = nullptr;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        const config::ConfigRow<acquire::CFGCOMMPORT>& item = snapshot.ports.at(i);
        const acquire::CFGCOMMPORT& port = item.row;
        if (port.PORTINSECTID != row.MASTERPORTINSECTID
            || (!anyNode && port.NODEALIAID != row.NODEALIAID)
            || (!anySection && port.SECTID != row.SECTID)) {
            continue;
        }
        if (!item.isNull(QStringLiteral("PORTUSAGE"))
            && port.PORTUSAGE != protocol::CommPortUsageMonitoring) {
            continue;
        }
        if (found != nullptr) {
            return nullptr;
        }
        found = &item;
    }
    return found;
}

QString rowText(qint64 hostId, const acquire::CFGDIAODUSIG& row)
{
    return QStringLiteral("转发通道 %1 转发表 ID=%2（DDSEQID=%3，%4）")
        .arg(static_cast<qlonglong>(hostId))
        .arg(static_cast<qlonglong>(row.ID))
        .arg(static_cast<qlonglong>(row.DDSEQID))
        .arg(row.CHANNELNAME);
}

// 遥测的上送形式、比例与死区。归一化没有满度值时按 1 处理并写日志。
void setAnalogForm(const PointIndex& index, const acquire::CFGDIAODUSIG& row,
                   const RTANALOG& analog, qint64 hostId, PointBinding* point)
{
    point->analogForm = dispatchAnalogFormOf(row.SIGSUBTYPE);
    const double modelScope = index.scopeModels.value(analog.YCPROPERTYNAME.trimmed(), 0.0);
    point->fullScale = dispatchFullScaleOf(row.YCSCOPE, modelScope);
    point->scaleFactor = dispatchScaleFactorOf(row.SCALE);
    point->ycDeadband = row.YCRANGE > 0.0 ? row.YCRANGE : 0.0;
    if (point->analogForm == AnalogForm::Normalized && point->fullScale <= 0.0) {
        logError(QStringLiteral("%1 按归一化上送，但 YCSCOPE 和遥测调度范围都没有满度值，"
                                "按满度 1 处理")
                     .arg(rowText(hostId, row)));
    }
}

// 转发表一行加进通道。monitorIds、controlIds 是已用的信息体地址，同类里重复的跳过。
void addSignal(const PointIndex& index, const acquire::CFGDIAODUSIG& row, qint64 hostId,
               const QHash<qint64, const acquire::CFGDIAODUSIG*>& analogFwdByYcId,
               QSet<qint64>* monitorIds, QSet<qint64>* controlIds, PortConfig* config)
{
    if (row.DDSEQID < 0 || row.DDSEQID > 0xFFFFFF) {
        logError(QStringLiteral("%1：信息体地址超出 24 位范围（0..16777215），不转发")
                     .arg(rowText(hostId, row)));
        return;
    }
    bool ambiguous = false;
    const Target target = resolveTarget(index, row, &ambiguous);
    if (target.kind == TargetKind::None) {
        const QString why =
            ambiguous ? QStringLiteral("SIGTYPE 没有给出类型，(UNITID, CHANNELID) 在多张点表里都有")
                      : QStringLiteral("实时库里找不到 (UNITID, CHANNELID) 对应的点");
        logError(QStringLiteral("%1：%2，不转发").arg(rowText(hostId, row)).arg(why));
        return;
    }
    if (target.kind == TargetKind::Control || target.kind == TargetKind::Setpoint) {
        if (controlIds->contains(row.DDSEQID)) {
            logError(QStringLiteral("%1：遥控/遥设序号重复，不转发").arg(rowText(hostId, row)));
            return;
        }
        controlIds->insert(row.DDSEQID);
        ControlBinding control;
        control.ctrlSignalId = target.signalId;
        control.targetKind = (target.kind == TargetKind::Setpoint)
                                 ? rtdb::SetpointTargetArpSet
                                 : rtdb::SetpointTargetControl;
        control.pointId = static_cast<int>(row.DDSEQID);
        const acquire::CFGDIAODUSIG* linkedAnalogFwd =
            target.analog != nullptr ? analogFwdByYcId.value(target.analog->YCSIGNALID, nullptr)
                                     : nullptr;
        const double modelScope =
            target.analog != nullptr
                ? index.scopeModels.value(target.analog->YCPROPERTYNAME.trimmed(), 0.0)
                : 0.0;
        double rowScope = row.YCSCOPE;
        if (rowScope <= 0.0 && linkedAnalogFwd != nullptr && linkedAnalogFwd->YCSCOPE > 0.0) {
            rowScope = linkedAnalogFwd->YCSCOPE;
        }
        double fullScale = dispatchFullScaleOf(rowScope, modelScope);
        if (fullScale <= 0.0 && target.analog != nullptr && target.analog->SCOPE > 0.0) {
            fullScale = target.analog->SCOPE;
        }
        control.dispatchFullScale = fullScale;
        control.dispatchScaleFactor =
            (row.SCALE != 0.0 || linkedAnalogFwd == nullptr) ? row.SCALE : linkedAnalogFwd->SCALE;
        config->controls.append(control);
        return;
    }
    const qint64 roleKey = static_cast<qint64>(target.kind) * (Q_INT64_C(1) << 32) + row.DDSEQID;
    if (monitorIds->contains(roleKey)) {
        logError(QStringLiteral("%1：同类序号重复，不转发").arg(rowText(hostId, row)));
        return;
    }
    monitorIds->insert(roleKey);
    PointBinding point;
    point.pointId = static_cast<int>(row.DDSEQID);
    point.signalId = target.signalId;
    if (target.kind == TargetKind::Analog) {
        point.role = protocol::RoleAnalog;
        setAnalogForm(index, row, *target.analog, hostId, &point);
    } else if (target.kind == TargetKind::Digital) {
        point.role = protocol::RoleDigital;
        point.soeTransfer = row.YXSOETRANSFER != 0;
    } else {
        point.role = protocol::RolePower;
    }
    config->points.append(point);
}

// 本主机转发通道引用的转发表行：同转发表编号（CFGHOST.DDNO），节点有值时节点也要相同；VALIDFLAG 为 0 的跳过。
void addSignals(const config::ConfigSnapshot& snapshot, const PointIndex& index,
                const config::ConfigRow<acquire::CFGHOST>& host, PortConfig* config)
{
    if (host.isNull(QStringLiteral("DDNO")) || host.row.DDNO <= 0) {
        return;
    }
    const bool anyNode = host.isNull(QStringLiteral("NODEALIAID"));
    QHash<qint64, const acquire::CFGDIAODUSIG*> analogFwdByYcId;
    for (int i = 0; i < snapshot.dispatchSignals.size(); ++i) {
        const config::ConfigRow<acquire::CFGDIAODUSIG>& item = snapshot.dispatchSignals.at(i);
        if (item.row.DDNO != host.row.DDNO
            || (!anyNode && item.row.NODEALIAID != host.row.NODEALIAID)) {
            continue;
        }
        if (!item.isNull(QStringLiteral("VALIDFLAG")) && item.row.VALIDFLAG == 0) {
            continue;
        }
        bool ambiguous = false;
        const Target target = resolveTarget(index, item.row, &ambiguous);
        if (target.kind == TargetKind::Analog && target.signalId > 0
            && !analogFwdByYcId.contains(target.signalId)) {
            analogFwdByYcId.insert(target.signalId, &item.row);
        }
    }
    QSet<qint64> monitorIds;
    QSet<qint64> controlIds;
    for (int i = 0; i < snapshot.dispatchSignals.size(); ++i) {
        const config::ConfigRow<acquire::CFGDIAODUSIG>& item = snapshot.dispatchSignals.at(i);
        if (item.row.DDNO != host.row.DDNO
            || (!anyNode && item.row.NODEALIAID != host.row.NODEALIAID)) {
            continue;
        }
        if (!item.isNull(QStringLiteral("VALIDFLAG")) && item.row.VALIDFLAG == 0) {
            continue;
        }
        addSignal(index, item.row, host.row.ID, analogFwdByYcId, &monitorIds, &controlIds, config);
    }
}

bool resInfoFlagEnabled(const QHash<QString, QString>& keys, const QString& key)
{
    if (!keys.contains(key)) {
        return false;
    }
    const QString text = keys.value(key).trimmed().toUpper();
    bool ok = false;
    const int v = text.toInt(&ok);
    if (ok) {
        return v != 0;
    }
    return text == QStringLiteral("TRUE") || text == QStringLiteral("YES")
           || text == QStringLiteral("ON");
}

PortConfig hostConfigOf(const config::ConfigSnapshot& snapshot, const PointIndex& index,
                        const config::ConfigRow<acquire::CFGHOST>& host, int controlTimeoutMs,
                        QSet<qint64>* dispatchPortIds, const QSet<qint64>* dualNetNodeAliaIds)
{
    const acquire::CFGHOST& row = host.row;
    PortConfig config;
    config.hostId = row.ID;
    config.forwardTableNo = row.DDNO;
    config.controlTimeoutMs = controlTimeoutMs;
    config.commonAddress = 1;
    config.fullScaleCode =
        row.FULLSCALE > 0 ? static_cast<int>(row.FULLSCALE) : kDispatchFullCode;
    bool filterYxOk = false;
    const qint64 filterYxId = row.FILTERYX.trimmed().toLongLong(&filterYxOk);
    if (filterYxOk && filterYxId > 0) {
        config.controlEnableYxId = filterYxId;
        config.controlEnableYxState =
            host.isNull(QStringLiteral("FILTERYXSTATE")) ? 1 : static_cast<int>(row.FILTERYXSTATE);
    }

    qint64 protocolId = row.PROTOCOLID;
    const config::ConfigRow<acquire::CFGCOMMPORT>* port = hostPortOf(snapshot, host);
    const QHash<QString, QString> portResInfo =
        port != nullptr ? config::resInfoValues(port->row.RESINFO) : QHash<QString, QString>();
    const QHash<QString, QString> hostResInfo = config::resInfoValues(row.RESINFO);
    if (port != nullptr) {
        config.port = commPortLinkOf(port->row);
        config.channelName = row.HOSTPORTDESCRIPTION.trimmed().isEmpty()
                                 ? port->row.PORTNAME.trimmed()
                                 : row.HOSTPORTDESCRIPTION.trimmed();
        dispatchPortIds->insert(port->row.PORTID);
        applyIec104Keys(portResInfo, &config.iec104);
        if (host.isNull(QStringLiteral("PROTOCOLID")) || protocolId == 0) {
            protocolId = port->row.PORTPROTOCOLID;
        }
    } else {
        config.port.NODEALIAID = row.NODEALIAID;
        config.port.PORTPROTOCOLID = protocolId;
        config.port.net.PARANETPORT = -1;
        config.channelName = row.HOSTPORTDESCRIPTION.trimmed();
        logError(QStringLiteral("主机转发通道 %1 找不到挂接的监控口"
                                "（SECTID=%2，MASTERPORTINSECTID=%3）")
                     .arg(static_cast<qlonglong>(row.ID))
                     .arg(static_cast<qlonglong>(row.SECTID))
                     .arg(static_cast<qlonglong>(row.MASTERPORTINSECTID)));
    }
    const bool hostDualNet =
        (dualNetNodeAliaIds != nullptr && dualNetNodeAliaIds->contains(config.port.NODEALIAID))
        || (port != nullptr && (!port->row.PARANETADDRB.trimmed().isEmpty()
                                || port->row.SLAVEPORTINSECTID > 0))
        || resInfoFlagEnabled(portResInfo, QStringLiteral("DOUBLENET"))
        || resInfoFlagEnabled(portResInfo, QStringLiteral("BDOUBLENET"))
        || resInfoFlagEnabled(hostResInfo, QStringLiteral("DOUBLENET"))
        || resInfoFlagEnabled(hostResInfo, QStringLiteral("BDOUBLENET"));
    const QString rawNetParam = row.NETPORTPARAM.trimmed();
    if (!rawNetParam.isEmpty()) {
        HostNetParam netParam;
        if (parseHostNetPortParam(rawNetParam, &netParam, hostDualNet)) {
            config.allowedMasterIps = netParam.allowedIps;
            config.restrictMasterIps = netParam.hasConfiguredMasterIp;
            if (netParam.listenPort > 0 && config.port.net.PARANETPORT <= 0) {
                config.port.net.PARANETPORT = netParam.listenPort;
            }
            if (netParam.hasConfiguredMasterIp && netParam.allowedIps.isEmpty()) {
                logError(QStringLiteral("主机转发通道 %1 的 NETPORTPARAM 主站 IP 全部非法，按故障安全拒连：%2")
                             .arg(static_cast<qlonglong>(row.ID))
                             .arg(rawNetParam));
            }
        } else {
            config.restrictMasterIps = true;
            logError(QStringLiteral("主机转发通道 %1 的 NETPORTPARAM 格式非法，按故障安全拒连：%2")
                         .arg(static_cast<qlonglong>(row.ID))
                         .arg(rawNetParam));
        }
    }
    config.kind = portKindOf(protocolId);
    addSignals(snapshot, index, host, &config);
    // 先应用挂接监控口 CFGCOMMPORT.RESINFO 中的转发参数与基址，再应用 CFGHOST 列与 RESINFO 覆盖
    // （随后本机 front.ini [CFGHOST.<ID>] 可再覆盖）。
    if (!portResInfo.isEmpty()) {
        applyForwardKeys(portResInfo, &config);
    }
    if (!host.isNull(QStringLiteral("SLAVESTATIONID")) && row.SLAVESTATIONID > 0) {
        config.commonAddress = static_cast<int>(row.SLAVESTATIONID);
    }
    applyForwardKeys(hostResInfo, &config);
    return config;
}

}  // namespace

QVector<PortConfig> dispatchForwardsOf(const config::ConfigSnapshot& snapshot, int controlTimeoutMs,
                                       QSet<qint64>* dispatchPortIds,
                                       const QSet<qint64>* dualNetNodeAliaIds)
{
    QVector<PortConfig> forwards;
    const PointIndex index = indexOf(snapshot);
    for (int i = 0; i < snapshot.hosts.size(); ++i) {
        const config::ConfigRow<acquire::CFGHOST>& host = snapshot.hosts.at(i);
        if (!host.isNull(QStringLiteral("ISUSED")) && host.row.ISUSED == 0) {
            logInfo(QStringLiteral("主机转发通道 %1 未启用，跳过")
                        .arg(static_cast<qlonglong>(host.row.ID)));
            continue;
        }
        forwards.append(hostConfigOf(snapshot, index, host, controlTimeoutMs, dispatchPortIds,
                                     dualNetNodeAliaIds));
    }
    return forwards;
}

}  // namespace front
}  // namespace arp
