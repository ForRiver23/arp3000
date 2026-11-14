#include "arp/front/dispatch_forward_config.h"

#include "comm_port_link.h"

#include "arp/config/config_snapshot.h"
#include "arp/front/dispatch_convention.h"
#include "arp/front/front_log.h"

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
    // 遥测属性名（YCDDSCOPEMODEL.YCPROPERTYNAME）到调度满度值 DDSCOPE。
    QHash<QString, double> scopeModels;
};

enum class TargetKind { None, Analog, Digital, Power, Control };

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
    }
    if (table != nullptr && table->contains(key)) {
        target.kind = kind;
        target.signalId = table->value(key);
    }
    return target;
}

// SIGTYPE 认识时只在对应的表里找；不认识时在四张表里找，恰好一张表有才算数。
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
                                TargetKind::Control};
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

// 调度通道挂的端口，规则见头文件。找不到或不唯一返回空。
const config::ConfigRow<acquire::CFGCOMMPORT>* dispatchPortOf(
    const config::ConfigSnapshot& snapshot, const config::ConfigRow<acquire::CFGDIAODU>& dispatch)
{
    const acquire::CFGDIAODU& row = dispatch.row;
    if (dispatch.isNull(QStringLiteral("SLAVEPORTINSECTID"))) {
        return nullptr;
    }
    const bool anyNode = dispatch.isNull(QStringLiteral("NODEALIAID"));
    const bool anySection = dispatch.isNull(QStringLiteral("SECTALIAID")) || row.SECTALIAID == 0;
    QSet<qint64> sections;
    for (int i = 0; !anySection && i < snapshot.sections.size(); ++i) {
        const acquire::CFGSECTION& section = snapshot.sections.at(i).row;
        if ((anyNode || section.NODEALIAID == row.NODEALIAID)
            && section.SECTALIAID == row.SECTALIAID) {
            sections.insert(section.SECTID);
        }
    }
    const config::ConfigRow<acquire::CFGCOMMPORT>* found = nullptr;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        const acquire::CFGCOMMPORT& port = snapshot.ports.at(i).row;
        if (port.PORTINSECTID != row.SLAVEPORTINSECTID
            || (!anyNode && port.NODEALIAID != row.NODEALIAID)
            || (!anySection && !sections.contains(port.SECTID))) {
            continue;
        }
        if (found != nullptr) {
            return nullptr;
        }
        found = &snapshot.ports.at(i);
    }
    return found;
}

QString rowText(qint64 diaoduId, const acquire::CFGDIAODUSIG& row)
{
    return QStringLiteral("调度通道 %1 转发表 ID=%2（DDSEQID=%3，%4）")
        .arg(static_cast<qlonglong>(diaoduId))
        .arg(static_cast<qlonglong>(row.ID))
        .arg(static_cast<qlonglong>(row.DDSEQID))
        .arg(row.CHANNELNAME);
}

// 遥测的上送形式与比例。归一化没有满度值时按 1 处理并写日志。
void setAnalogForm(const PointIndex& index, const acquire::CFGDIAODUSIG& row,
                   const RTANALOG& analog, qint64 diaoduId, PointBinding* point)
{
    point->analogForm = dispatchAnalogFormOf(row.SIGSUBTYPE);
    const double modelScope = index.scopeModels.value(analog.YCPROPERTYNAME.trimmed(), 0.0);
    point->fullScale = dispatchFullScaleOf(row.YCSCOPE, modelScope);
    point->scaleFactor = dispatchScaleFactorOf(row.SCALE);
    if (point->analogForm == AnalogForm::Normalized && point->fullScale <= 0.0) {
        logError(QStringLiteral("%1 按归一化上送，但 YCSCOPE 和遥测调度范围都没有满度值，"
                                "按满度 1 处理")
                     .arg(rowText(diaoduId, row)));
    }
}

// 转发表一行加进通道。monitorIds、controlIds 是已用的信息体地址，同类里重复的跳过。
void addSignal(const PointIndex& index, const acquire::CFGDIAODUSIG& row, qint64 diaoduId,
               QSet<qint64>* monitorIds, QSet<qint64>* controlIds, PortConfig* config)
{
    bool ambiguous = false;
    const Target target = resolveTarget(index, row, &ambiguous);
    if (target.kind == TargetKind::None) {
        const QString why =
            ambiguous ? QStringLiteral("SIGTYPE 没有给出类型，(UNITID, CHANNELID) 在多张点表里都有")
                      : QStringLiteral("实时库里找不到 (UNITID, CHANNELID) 对应的点");
        logError(QStringLiteral("%1：%2，不转发").arg(rowText(diaoduId, row)).arg(why));
        return;
    }
    if (target.kind == TargetKind::Control) {
        if (controlIds->contains(row.DDSEQID)) {
            logError(QStringLiteral("%1：遥控序号重复，不转发").arg(rowText(diaoduId, row)));
            return;
        }
        controlIds->insert(row.DDSEQID);
        ControlBinding control;
        control.ctrlSignalId = target.signalId;
        control.pointId = static_cast<int>(row.DDSEQID);
        config->controls.append(control);
        return;
    }
    const qint64 roleKey = static_cast<qint64>(target.kind) * (Q_INT64_C(1) << 32) + row.DDSEQID;
    if (monitorIds->contains(roleKey)) {
        logError(QStringLiteral("%1：同类序号重复，不转发").arg(rowText(diaoduId, row)));
        return;
    }
    monitorIds->insert(roleKey);
    PointBinding point;
    point.pointId = static_cast<int>(row.DDSEQID);
    point.signalId = target.signalId;
    if (target.kind == TargetKind::Analog) {
        point.role = protocol::RoleAnalog;
        setAnalogForm(index, row, *target.analog, diaoduId, &point);
    } else if (target.kind == TargetKind::Digital) {
        point.role = protocol::RoleDigital;
        point.soeTransfer = row.YXSOETRANSFER != 0;
    } else {
        point.role = protocol::RolePower;
    }
    config->points.append(point);
}

// 本调度通道的转发表行：同调度编号，调度通道的节点有值时节点也要相同；VALIDFLAG 为 0 的跳过。
void addSignals(const config::ConfigSnapshot& snapshot, const PointIndex& index,
                const config::ConfigRow<acquire::CFGDIAODU>& dispatch, PortConfig* config)
{
    const bool anyNode = dispatch.isNull(QStringLiteral("NODEALIAID"));
    QSet<qint64> monitorIds;
    QSet<qint64> controlIds;
    for (int i = 0; i < snapshot.dispatchSignals.size(); ++i) {
        const config::ConfigRow<acquire::CFGDIAODUSIG>& item = snapshot.dispatchSignals.at(i);
        if (item.row.DDNO != dispatch.row.DDNO
            || (!anyNode && item.row.NODEALIAID != dispatch.row.NODEALIAID)) {
            continue;
        }
        if (!item.isNull(QStringLiteral("VALIDFLAG")) && item.row.VALIDFLAG == 0) {
            continue;
        }
        addSignal(index, item.row, dispatch.row.DIAODUID, &monitorIds, &controlIds, config);
    }
}

PortConfig dispatchConfigOf(const config::ConfigSnapshot& snapshot, const PointIndex& index,
                            const config::ConfigRow<acquire::CFGDIAODU>& dispatch,
                            int controlTimeoutMs, QSet<qint64>* dispatchPortIds)
{
    const acquire::CFGDIAODU& row = dispatch.row;
    PortConfig config;
    config.DIAODUID = row.DIAODUID;
    config.controlTimeoutMs = controlTimeoutMs;
    config.commonAddress = row.SLAVESTATIONID > 0 ? static_cast<int>(row.SLAVESTATIONID) : 1;
    qint64 protocolId = row.PROTOCOLID;
    const config::ConfigRow<acquire::CFGCOMMPORT>* port = dispatchPortOf(snapshot, dispatch);
    if (port != nullptr) {
        config.port = commPortLinkOf(port->row);
        config.channelName = port->row.PORTNAME.trimmed();
        dispatchPortIds->insert(port->row.PORTID);
        if (dispatch.isNull(QStringLiteral("PROTOCOLID")) || protocolId == 0) {
            protocolId = port->row.PORTPROTOCOLID;
        }
    } else {
        config.port.PORTPROTOCOLID = protocolId;
        config.port.net.PARANETPORT = -1;
        logError(QStringLiteral("调度通道 %1 找不到挂接的端口"
                                "（SECTALIAID=%2，SLAVEPORTINSECTID=%3）")
                     .arg(static_cast<qlonglong>(row.DIAODUID))
                     .arg(static_cast<qlonglong>(row.SECTALIAID))
                     .arg(static_cast<qlonglong>(row.SLAVEPORTINSECTID)));
    }
    config.kind = portKindOf(protocolId);
    addSignals(snapshot, index, dispatch, &config);
    return config;
}

}  // namespace

QVector<PortConfig> dispatchForwardsOf(const config::ConfigSnapshot& snapshot, int controlTimeoutMs,
                                       QSet<qint64>* dispatchPortIds)
{
    QVector<PortConfig> forwards;
    const PointIndex index = indexOf(snapshot);
    for (int i = 0; i < snapshot.dispatches.size(); ++i) {
        const config::ConfigRow<acquire::CFGDIAODU>& dispatch = snapshot.dispatches.at(i);
        if (!dispatch.isNull(QStringLiteral("ISUSED")) && dispatch.row.ISUSED == 0) {
            logInfo(QStringLiteral("调度通道 %1 未启用，跳过")
                        .arg(static_cast<qlonglong>(dispatch.row.DIAODUID)));
            continue;
        }
        forwards.append(
            dispatchConfigOf(snapshot, index, dispatch, controlTimeoutMs, dispatchPortIds));
    }
    return forwards;
}

}  // namespace front
}  // namespace arp
