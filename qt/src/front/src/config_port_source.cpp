#include "arp/front/config_port_source.h"

#include "comm_port_link.h"

#include "arp/config/comm_mount.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_lookup.h"
#include "arp/db/database.h"
#include "arp/front/dispatch_forward_config.h"
#include "arp/front/front_log.h"
#include "arp/front/ini_port_source.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/scada/records.h"
#include "arp/wf/wf_config_loader.h"

#include <QHash>

#include <cstdint>

namespace arp {
namespace front {

// 编译期核对 arp_protocol 与 arp_config 的权威枚举一致，防止两处漂移。
static_assert(protocol::CommPortTypePhysicalNet == config::kCommPortTypePhysicalNet,
              "PORTTYPE physical net mismatch");
static_assert(protocol::CommPortTypeCan == config::kCommPortTypeCan, "PORTTYPE CAN mismatch");
static_assert(protocol::CommPortTypeSerial == config::kCommPortTypeSerial,
              "PORTTYPE serial mismatch");
static_assert(protocol::CommPortTypeSerial485 == config::kCommPortTypeSerial485,
              "PORTTYPE RS485 mismatch");
static_assert(protocol::CommPortTypeNetwork == config::kCommPortTypeNetwork,
              "PORTTYPE ETH mismatch");
static_assert(protocol::CommPortUsageMonitoring == config::kCommPortUsageMonitoring,
              "PORTUSAGE monitoring mismatch");
static_assert(protocol::CommPortUsageAcquisition == config::kCommPortUsageAcquisition,
              "PORTUSAGE acquisition mismatch");
static_assert(protocol::SerialStopBitsOne == config::kSerialStopBitsOne
                  && protocol::SerialStopBitsOneAndHalf == config::kSerialStopBitsOneAndHalf
                  && protocol::SerialStopBitsTwo == config::kSerialStopBitsTwo,
              "PARAASYNSTOPBIT enum mismatch");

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
    // CFGCOMMPORT.MAINSLAVE：0 未区分、1 主口（A 网）、2 备口（B 网）。
    link.net.useBackup = (row.MAINSLAVE == 2);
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

ControlBinding controlBindingOf(const config::ConfigRow<RTCONTROL> &item, PortKind kind,
                                int deviceAddress)
{
    const RTCONTROL &control = item.row;
    ControlBinding binding;
    binding.ctrlSignalId = control.CTRLSIGNALID;
    binding.deviceAddress = deviceAddress;
    binding.unitId = control.UNITID;
    binding.unitPointNo = static_cast<int>(control.CLOSEPOINTID);
    binding.controlType = static_cast<int>(control.CONTROLTYPE);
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

// RTNODEINFO 节点级双网配置（表列：NODEALIAID, BDOUBLENET, DOUBLEMAINORMAINSLAVE, CARD1YXID, CARD2YXID, ABFLAG）。
struct NodeDualInfo {
    int bDoubleNet;
    int doubleMainOrMainSlave;
    qint64 card1YxId;
    qint64 card2YxId;
    qint64 abFlag;

    NodeDualInfo()
        : bDoubleNet(0), doubleMainOrMainSlave(0), card1YxId(0), card2YxId(0), abFlag(-1)
    {
    }
};

// 未挂通讯口的 IEC 61850 装置合成端口号：使用 -(UNITID + 1)，使 UNITID=1 编为 -2，
// 彻底避开 proto_page::kNoPortId (-1) 冲突（与 client/port_names.cpp 口径一致）。
qint64 syntheticIec61850PortId(qint64 unitId)
{
    return -(unitId + 1);
}

QHash<qint64, NodeDualInfo> loadNodeDualInfo(arp::db::Database &db)
{
    QHash<qint64, NodeDualInfo> byAliaId;
    QList<DbRow> rows;
    QString err;
    const QString sql = QStringLiteral(
        "SELECT \"NODEALIAID\", \"BDOUBLENET\", \"DOUBLEMAINORMAINSLAVE\", "
        "\"CARD1YXID\", \"CARD2YXID\", \"ABFLAG\" FROM \"RTNODEINFO\"");
    if (!db.queryRows(sql, QList<DbParam>(), &rows, &err)) {
        return byAliaId;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        if (row.size() < 6 || row.at(0).isNull()) {
            continue;
        }
        const qint64 aliaId = row.at(0).toInteger(0);
        NodeDualInfo &info = byAliaId[aliaId];
        if (!row.at(1).isNull() && row.at(1).toInteger(0) != 0) {
            info.bDoubleNet = static_cast<int>(row.at(1).toInteger(0));
        }
        if (!row.at(2).isNull() && row.at(2).toInteger(0) != 0) {
            info.doubleMainOrMainSlave = static_cast<int>(row.at(2).toInteger(0));
        }
        if (!row.at(3).isNull() && row.at(3).toInteger(0) > 0 && info.card1YxId <= 0) {
            info.card1YxId = row.at(3).toInteger(0);
        }
        if (!row.at(4).isNull() && row.at(4).toInteger(0) > 0 && info.card2YxId <= 0) {
            info.card2YxId = row.at(4).toInteger(0);
        }
        if (!row.at(5).isNull() && info.abFlag < 0) {
            info.abFlag = row.at(5).toInteger(-1);
        }
    }
    return byAliaId;
}

protocol::DualNetBinding bindingOf(const RTUNITINFO &unit, const NodeDualInfo *node)
{
    protocol::DualNetBinding binding;
    binding.doubleNet = static_cast<int>(unit.DOUBLENET);
    binding.bDoubleNet = (node != nullptr && node->bDoubleNet != 0)
                             ? node->bDoubleNet
                             : static_cast<int>(unit.DOUBLENET);
    binding.doubleMainOrMainSlave = node != nullptr ? node->doubleMainOrMainSlave : 0;
    binding.card1YxId = node != nullptr ? node->card1YxId : 0;
    binding.card2YxId = node != nullptr ? node->card2YxId : 0;
    binding.aYxId = unit.AYXID;
    binding.bYxId = unit.BYXID;
    binding.aChannelUsingYxId = unit.ACHANNELUSINGYXID;
    binding.bChannelUsingYxId = unit.BCHANNELUSINGYXID;
    binding.portA = static_cast<int>(unit.PORTA);
    binding.portB = static_cast<int>(unit.PORTB);
    return binding;
}

QString replaceIedPrefix(const QString &raw, const QString &serverName, const QString &iedName)
{
    if (serverName.isEmpty() || iedName.isEmpty() || serverName == iedName) {
        return raw;
    }
    if (raw.startsWith(serverName)) {
        return iedName + raw.mid(serverName.size());
    }
    return raw;
}

// 单次线性预索引：避免每台装置挂接点表、61850 关联与模型时全表扫描形成 O(装置数 × 点数) 退化。
struct SnapshotIndex {
    QHash<qint64, QVector<const config::ConfigRow<RTANALOG> *> > analogsByUnit;
    QHash<qint64, QVector<const config::ConfigRow<RTDIGITAL> *> > digitalsByUnit;
    QHash<qint64, QVector<const config::ConfigRow<RTPOWER> *> > powersByUnit;
    QHash<qint64, QVector<const config::ConfigRow<RTCONTROL> *> > controlsByUnit;
    QHash<qint64, QVector<const config::ConfigRow<ARPSET> *> > setpointsByUnit;
    QHash<qint64, const config::ConfigRow<CFGUNITMODEL> *> modelsById;
    QHash<qint64, QVector<const acquire::RCBTABLE61850 *> > rcbsByModel;
    QHash<qint64, QVector<const acquire::VARASSOCTABLE61850 *> > varsByDevice;
    QHash<qint64, QVector<const acquire::SOEASSOCTABLE61850 *> > soesByDevice;
    QVector<QVector<const config::ConfigRow<RTUNITINFO> *> > unitsByPort;
    QHash<qint64, NodeDualInfo> nodesByAliaId;
};

SnapshotIndex buildSnapshotIndex(const config::ConfigSnapshot &snapshot,
                                 const QVector<int> &unitPorts)
{
    SnapshotIndex idx;
    idx.analogsByUnit.reserve(snapshot.units.size());
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const config::ConfigRow<RTANALOG> &item = snapshot.analogs.at(i);
        idx.analogsByUnit[item.row.UNITID].append(&item);
    }
    idx.digitalsByUnit.reserve(snapshot.units.size());
    for (int i = 0; i < snapshot.digitals.size(); ++i) {
        const config::ConfigRow<RTDIGITAL> &item = snapshot.digitals.at(i);
        idx.digitalsByUnit[item.row.UNITID].append(&item);
    }
    idx.powersByUnit.reserve(snapshot.units.size());
    for (int i = 0; i < snapshot.powers.size(); ++i) {
        const config::ConfigRow<RTPOWER> &item = snapshot.powers.at(i);
        idx.powersByUnit[item.row.UNITID].append(&item);
    }
    idx.controlsByUnit.reserve(snapshot.units.size());
    for (int i = 0; i < snapshot.controls.size(); ++i) {
        const config::ConfigRow<RTCONTROL> &item = snapshot.controls.at(i);
        idx.controlsByUnit[item.row.UNITID].append(&item);
    }
    idx.setpointsByUnit.reserve(snapshot.units.size());
    for (int i = 0; i < snapshot.setpoints.size(); ++i) {
        const config::ConfigRow<ARPSET> &item = snapshot.setpoints.at(i);
        idx.setpointsByUnit[item.row.UNITID].append(&item);
    }
    idx.modelsById.reserve(snapshot.unitModels.size());
    for (int i = 0; i < snapshot.unitModels.size(); ++i) {
        const config::ConfigRow<CFGUNITMODEL> &item = snapshot.unitModels.at(i);
        idx.modelsById.insert(item.row.UNITMODELID, &item);
    }
    for (int i = 0; i < snapshot.iec61850Rcbs.size(); ++i) {
        const acquire::RCBTABLE61850 &row = snapshot.iec61850Rcbs.at(i).row;
        idx.rcbsByModel[row.MODELID].append(&row);
    }
    for (int i = 0; i < snapshot.iec61850VarAssocs.size(); ++i) {
        const acquire::VARASSOCTABLE61850 &row = snapshot.iec61850VarAssocs.at(i).row;
        idx.varsByDevice[row.DEVICEID].append(&row);
    }
    for (int i = 0; i < snapshot.iec61850SoeAssocs.size(); ++i) {
        const acquire::SOEASSOCTABLE61850 &row = snapshot.iec61850SoeAssocs.at(i).row;
        idx.soesByDevice[row.DEVICEID].append(&row);
    }
    idx.unitsByPort.resize(snapshot.ports.size());
    for (int i = 0; i < unitPorts.size() && i < snapshot.units.size(); ++i) {
        const int portIdx = unitPorts.at(i);
        if (portIdx >= 0 && portIdx < idx.unitsByPort.size()) {
            idx.unitsByPort[portIdx].append(&snapshot.units.at(i));
        }
    }
    return idx;
}

void appendUnitPointsAndControls(const SnapshotIndex &index, const RTUNITINFO &unit, PortKind kind,
                                 PortConfig *config)
{
    const qint64 unitId = unit.UNITID;
    const int unitAddress = static_cast<int>(unit.COMMADDR);
    const config::ConfigRow<CFGUNITMODEL> *modelRow =
        index.modelsById.value(unit.UNITMODELID, nullptr);
    const bool isVirtual = (modelRow != nullptr && modelRow->row.VIRTUALFLAG != 0);
    const int parallelCtrl =
        unit.PARALLELCONTROLNUM > 0 ? static_cast<int>(unit.PARALLELCONTROLNUM) : 1;
    const int parallelSet = unit.PARALLELSETNUM > 0 ? static_cast<int>(unit.PARALLELSETNUM) : 1;
    QHash<qint64, const RTANALOG *> linkedAnalogByCtrl;
    QHash<qint64, const RTANALOG *> linkedAnalogByYs;
    const QVector<const config::ConfigRow<RTANALOG> *> analogs = index.analogsByUnit.value(unitId);
    for (int i = 0; i < analogs.size(); ++i) {
        const RTANALOG &point = analogs.at(i)->row;
        PointBinding pb = pointBindingOf(protocol::RoleAnalog, kind, point.POINTID, point.SEQINNODE,
                                         point.FUN, point.INF, point.YCSIGNALID);
        pb.unitId = unitId;
        pb.deviceAddress = unitAddress;
        pb.analogScale = point.SCALE;
        pb.analogScope = point.SCOPE;
        pb.analogTimesPara = point.TIMESPARA;
        pb.analogAddPara = point.ADDPARA;
        pb.analogPtOrCt = point.PTORCT;
        config->points.append(pb);
        if (point.LINKCTRLID > 0 && !linkedAnalogByCtrl.contains(point.LINKCTRLID)) {
            linkedAnalogByCtrl.insert(point.LINKCTRLID, &point);
        }
        if (point.LINKYSID > 0 && !linkedAnalogByYs.contains(point.LINKYSID)) {
            linkedAnalogByYs.insert(point.LINKYSID, &point);
        }
    }
    const QVector<const config::ConfigRow<RTDIGITAL> *> digitals =
        index.digitalsByUnit.value(unitId);
    for (int i = 0; i < digitals.size(); ++i) {
        const RTDIGITAL &point = digitals.at(i)->row;
        PointBinding pb = pointBindingOf(protocol::RoleDigital, kind, point.POINTID,
                                         point.SEQINNODE, point.FUN, point.INF, point.YXSIGNALID);
        pb.unitId = unitId;
        pb.deviceAddress = unitAddress;
        config->points.append(pb);
    }
    const QVector<const config::ConfigRow<RTPOWER> *> powers = index.powersByUnit.value(unitId);
    for (int i = 0; i < powers.size(); ++i) {
        const config::ConfigRow<RTPOWER> &item = *powers.at(i);
        const RTPOWER &point = item.row;
        const qint64 seq =
            item.isNull(QStringLiteral("SEQINNODE")) ? point.POINTID : point.SEQINNODE;
        PointBinding pb = pointBindingOf(protocol::RolePower, kind, point.POINTID, seq, 0, 0,
                                         point.YMSIGNALID);
        pb.unitId = unitId;
        pb.deviceAddress = unitAddress;
        pb.analogTimesPara = point.TIMESPARA;
        pb.analogAddPara = point.ADDPARA;
        pb.analogPtOrCt = point.PTORCT;
        config->points.append(pb);
    }
    const QVector<const config::ConfigRow<RTCONTROL> *> controls =
        index.controlsByUnit.value(unitId);
    for (int i = 0; i < controls.size(); ++i) {
        ControlBinding cb = controlBindingOf(*controls.at(i), kind, unitAddress);
        cb.targetKind = rtdb::SetpointTargetControl;
        cb.virtualDevice = isVirtual;
        cb.parallelControlNum = parallelCtrl;
        cb.parallelSetNum = parallelSet;
        const RTANALOG *linked = linkedAnalogByCtrl.value(cb.ctrlSignalId, nullptr);
        if (linked != nullptr) {
            cb.linkAnalogId = linked->YCSIGNALID;
            cb.analogScale = linked->SCALE;
            cb.analogScope = linked->SCOPE;
            cb.analogTimesPara = linked->TIMESPARA;
            cb.analogAddPara = linked->ADDPARA;
            cb.analogPtOrCt = linked->PTORCT;
        }
        config->controls.append(cb);
    }
    // ARPSET（遥设表）：按协议取 POINTID(104) 或 SEQINNODE(Modbus/其余)，并通过 RTANALOG.LINKYSID 关联反工程换算系数。
    const auto inferIec61850SpType = [](const QString &mmsVar, int fallbackType) -> int {
        const QString trimmed = mmsVar.trimmed();
        if (trimmed.endsWith(QStringLiteral("$f"), Qt::CaseInsensitive)) {
            return scada::control_type::SetpointFloat;
        }
        if (trimmed.endsWith(QStringLiteral("$ctlVal"), Qt::CaseInsensitive)
            || trimmed.endsWith(QStringLiteral("$i"), Qt::CaseInsensitive)
            || trimmed.endsWith(QStringLiteral("$ActSG"), Qt::CaseInsensitive)
            || trimmed.endsWith(QStringLiteral("$SGCB"), Qt::CaseInsensitive)) {
            return scada::control_type::SetpointScaled;
        }
        return fallbackType;
    };
    const QVector<const config::ConfigRow<ARPSET> *> setpoints =
        index.setpointsByUnit.value(unitId);
    for (int i = 0; i < setpoints.size(); ++i) {
        const ARPSET &sp = setpoints.at(i)->row;
        ControlBinding cb;
        cb.ctrlSignalId = sp.YSSIGNALID;
        cb.targetKind = rtdb::SetpointTargetArpSet;
        cb.deviceAddress = unitAddress;
        cb.unitId = unitId;
        cb.unitPointNo = static_cast<int>(sp.POINTID);
        cb.pointId = (kind == PortKind::Iec104) ? static_cast<int>(sp.POINTID)
                                                : static_cast<int>(sp.SEQINNODE);
        const int spType = (kind == PortKind::Iec61850)
                               ? inferIec61850SpType(sp.MMSVARNAME, config->defaultSetpointType)
                               : config->defaultSetpointType;
        cb.controlType = spType;
        cb.setpointType = spType;
        cb.setpointSbo = config->defaultSetpointSbo;
        cb.needCheckValue = (sp.NEEDCHECKVALUE != 0);
        cb.virtualDevice = isVirtual;
        cb.parallelControlNum = parallelCtrl;
        cb.parallelSetNum = parallelSet;
        const RTANALOG *linked = linkedAnalogByYs.value(sp.YSSIGNALID, nullptr);
        if (linked != nullptr) {
            cb.linkAnalogId = linked->YCSIGNALID;
            cb.analogScale = linked->SCALE;
            cb.analogScope = linked->SCOPE;
            cb.analogTimesPara = linked->TIMESPARA;
            cb.analogAddPara = linked->ADDPARA;
            cb.analogPtOrCt = linked->PTORCT;
        }
        config->controls.append(cb);
    }
}

void populateModbusUnit(const SnapshotIndex &index, const RTUNITINFO &unit,
                        const QString &portResInfoRaw, PortConfig *config)
{
    const config::ConfigRow<CFGUNITMODEL> *modelRow =
        index.modelsById.value(unit.UNITMODELID, nullptr);
    // 优先级：装置保留参数（RTUNITINFO.RESINFO + RES，或导入在 YCYXCHANNELLINKEDINFO 的 UTF-8 规则）
    // 高于装置模板保留参数（CFGUNITMODEL.RES + RESINFO），再回退端口级 RESINFO 规则。
    QStringList ruleLines = protocol::extractCombinedModbusRuleLines(unit.RESINFO, unit.RES);
    if (ruleLines.isEmpty() && !unit.YCYXCHANNELLINKEDINFO.isEmpty()) {
        ruleLines = protocol::extractModbusRuleLines(QString::fromUtf8(unit.YCYXCHANNELLINKEDINFO));
    }
    if (ruleLines.isEmpty() && modelRow != nullptr) {
        ruleLines = protocol::extractCombinedModbusRuleLines(modelRow->row.RES,
                                                             modelRow->row.RESINFO);
    }
    if (ruleLines.isEmpty() && !portResInfoRaw.isEmpty()) {
        ruleLines = protocol::extractModbusRuleLines(portResInfoRaw);
    }
    if (ruleLines.isEmpty()) {
        return;
    }
    protocol::ModbusUnitModel unitModel;
    QString parseErr;
    if (!protocol::parseModbusModelText(ruleLines.join(QLatin1Char(';')), &unitModel, true, nullptr,
                                        &parseErr)) {
        logError(QStringLiteral("端口 %1 装置 %2（%3）Modbus 保留参数解析失败：%4")
                     .arg(static_cast<qlonglong>(config->port.PORTID))
                     .arg(static_cast<qlonglong>(unit.UNITID))
                     .arg(unit.UNITNAME)
                     .arg(parseErr));
        return;
    }
    if (modelRow != nullptr && modelRow->row.IFPOLLINGTIME == 0 && config->modbusCsPeriodSec < 0) {
        // 模板未开启 IFPOLLINGTIME 时若未在端口显式配置 CSPERIOD，仍对显式写了「校时=...」的装置按默认对时周期执行；
        // 若端口显式配置 CSPERIOD=0 则禁用对时。
    }
    const int slaveAddr =
        unit.COMMADDR > 0 ? static_cast<int>(unit.COMMADDR)
                          : (config->slaveAddress > 0 ? config->slaveAddress : 1);
    bindModbusUnitModel(unit.UNITID, slaveAddr, unitModel, config);
}

void populateIec61850Unit(const SnapshotIndex &index, const RTUNITINFO &unit,
                          const QHash<QString, QString> &portResInfo, PortConfig *config)
{
    const config::ConfigRow<CFGUNITMODEL> *modelRow = index.modelsById.value(unit.UNITMODELID,
                                                                             nullptr);
    const QString serverName =
        modelRow != nullptr ? modelRow->row.SERVERNAME61850.trimmed() : QString();
    const QString iedName =
        unit.IEDNAME.trimmed().isEmpty() ? serverName : unit.IEDNAME.trimmed();

    Iec61850UnitConfig &u = config->iec61850;
    u.unitId = unit.UNITID;
    u.modelId = unit.UNITMODELID;
    u.serverName = serverName;
    u.iedName = iedName;

    // 扩展参数按 模板 RESINFO -> 装置 RESINFO -> 端口 RESINFO 叠加（后续 front.ini 再覆盖）。
    if (modelRow != nullptr && !modelRow->row.RESINFO.isEmpty()) {
        applyIec61850Keys(config::resInfoValues(modelRow->row.RESINFO), &u);
    }
    if (!unit.RESINFO.isEmpty()) {
        applyIec61850Keys(config::resInfoValues(unit.RESINFO), &u);
    }
    if (!portResInfo.isEmpty()) {
        applyIec61850Keys(portResInfo, &u);
    }

    // RCBTABLE61850：按 MODELID 装载并应用 SERVERNAME61850 -> IEDNAME 替换，剥离域名前缀保持域内项名。
    const QVector<const acquire::RCBTABLE61850 *> rcbs = index.rcbsByModel.value(unit.UNITMODELID);
    for (int i = 0; i < rcbs.size(); ++i) {
        const acquire::RCBTABLE61850 &rcbRow = *rcbs.at(i);
        protocol::Iec61850RcbConfig rcb;
        rcb.ldName = replaceIedPrefix(rcbRow.LDNAME.trimmed(), serverName, iedName);
        QString rawRcb = replaceIedPrefix(rcbRow.RCBNAME.trimmed(), serverName, iedName);
        const int slash = rawRcb.lastIndexOf(QLatin1Char('/'));
        if (slash >= 0) {
            if (rcb.ldName.isEmpty()) {
                rcb.ldName = rawRcb.left(slash).trimmed();
            }
            rawRcb = rawRcb.mid(slash + 1).trimmed();
        }
        rcb.rcbName = rawRcb;
        rcb.dataSetName = replaceIedPrefix(rcbRow.DATASETNAME.trimmed(), serverName, iedName);
        rcb.buffered = rcb.rcbName.contains(QStringLiteral("$BR$"));
        rcb.intgPdMs = rcb.buffered ? 180000 : 120000;
        u.rcbs.append(rcb);
    }

    // VARASSOCTABLE61850：按真实装置 DEVICEID 装载。
    const QVector<const acquire::VARASSOCTABLE61850 *> vars = index.varsByDevice.value(unit.UNITID);
    for (int i = 0; i < vars.size(); ++i) {
        const acquire::VARASSOCTABLE61850 &row = *vars.at(i);
        Iec61850VarBinding vb;
        vb.scadaLinkId = row.SCADALINKID;
        vb.appDataType = static_cast<int>(row.APPDATATYPE);
        vb.mmsDataType = static_cast<int>(row.MMSDATATYPE);
        vb.mmsVarName = replaceIedPrefix(row.MMSVARNAME.trimmed(), serverName, iedName);
        vb.dataSetName = replaceIedPrefix(row.DATASETNAME.trimmed(), serverName, iedName);
        vb.mmsLevel = row.MMSLEVEL.trimmed();
        u.vars.append(vb);
    }

    // SOEASSOCTABLE61850：按真实装置 DEVICEID 装载。
    const QVector<const acquire::SOEASSOCTABLE61850 *> soes = index.soesByDevice.value(unit.UNITID);
    for (int i = 0; i < soes.size(); ++i) {
        const acquire::SOEASSOCTABLE61850 &row = *soes.at(i);
        Iec61850SoeBinding sb;
        sb.scadaLinkId = row.SCADALINKID;
        sb.dataSetName = replaceIedPrefix(row.DATASETNAME.trimmed(), serverName, iedName);
        sb.stateIdx = static_cast<int>(row.STATEIDX);
        sb.stValLevel = row.STVALLEVEL.trimmed();
        sb.qLevel = row.QLEVEL.trimmed();
        sb.tLevel = row.TLEVEL.trimmed();
        u.soes.append(sb);
    }

    // RTCONTROL：带 MMSVARNAME 的控制点。
    const QVector<const config::ConfigRow<RTCONTROL> *> controls =
        index.controlsByUnit.value(unit.UNITID);
    for (int i = 0; i < controls.size(); ++i) {
        const RTCONTROL &ctrl = controls.at(i)->row;
        if (ctrl.MMSVARNAME.trimmed().isEmpty()) {
            continue;
        }
        Iec61850ControlBinding cb;
        cb.ctrlSignalId = ctrl.CTRLSIGNALID;
        cb.targetKind = rtdb::SetpointTargetControl;
        cb.mmsVarName = replaceIedPrefix(ctrl.MMSVARNAME.trimmed(), serverName, iedName);
        cb.stopMmsVarName = replaceIedPrefix(ctrl.YTSTOPMMSVARNAME.trimmed(), serverName, iedName);
        cb.controlType = static_cast<int>(ctrl.CONTROLTYPE);
        u.controls.append(cb);
    }
    // ARPSET：带 MMSVARNAME 的 61850 遥设点（按 MMS 叶子区分浮点 APC 与整型 INC/SGCB）。
    const QVector<const config::ConfigRow<ARPSET> *> setpoints =
        index.setpointsByUnit.value(unit.UNITID);
    for (int i = 0; i < setpoints.size(); ++i) {
        const ARPSET &sp = setpoints.at(i)->row;
        if (sp.MMSVARNAME.trimmed().isEmpty()) {
            continue;
        }
        Iec61850ControlBinding cb;
        cb.ctrlSignalId = sp.YSSIGNALID;
        cb.targetKind = rtdb::SetpointTargetArpSet;
        cb.mmsVarName = replaceIedPrefix(sp.MMSVARNAME.trimmed(), serverName, iedName);
        if (cb.mmsVarName.endsWith(QStringLiteral("$f"), Qt::CaseInsensitive)) {
            cb.controlType = scada::control_type::SetpointFloat;
        } else if (cb.mmsVarName.endsWith(QStringLiteral("$ctlVal"), Qt::CaseInsensitive)
                   || cb.mmsVarName.endsWith(QStringLiteral("$i"), Qt::CaseInsensitive)
                   || cb.mmsVarName.endsWith(QStringLiteral("$ActSG"), Qt::CaseInsensitive)
                   || cb.mmsVarName.endsWith(QStringLiteral("$SGCB"), Qt::CaseInsensitive)) {
            cb.controlType = scada::control_type::SetpointScaled;
        } else {
            cb.controlType = config->defaultSetpointType;
        }
        u.controls.append(cb);
    }
}

PortConfig syntheticIec61850PortOf(const SnapshotIndex &index,
                                   const config::ConfigRow<RTUNITINFO> &unitItem, int timeoutMs)
{
    const RTUNITINFO &unit = unitItem.row;
    const QHash<qint64, NodeDualInfo>::const_iterator nodeIt =
        index.nodesByAliaId.constFind(unit.NODEALIAID);
    const NodeDualInfo *nodeInfo =
        nodeIt != index.nodesByAliaId.constEnd() ? &nodeIt.value() : nullptr;
    PortConfig config;
    config.kind = PortKind::Iec61850;
    config.controlTimeoutMs = timeoutMs;
    const qint64 synthId = syntheticIec61850PortId(unit.UNITID);
    config.port.PORTID = synthId;
    config.port.PORTLOGICID = synthId;
    config.port.IFOPENED = (!unitItem.isNull(QStringLiteral("POWERON")) && unit.POWERON == 0) ? 0 : 1;
    config.port.PORTUSAGE = protocol::CommPortUsageAcquisition;
    config.port.NODEALIAID = unit.NODEALIAID;
    config.port.SITEID = unit.SITEID;
    config.port.PORTTYPE = protocol::CommPortTypeNetwork;
    config.port.PORTPROTOCOLID = kProtocolIdIec61850;
    const int portA = unit.PORTA > 0 ? static_cast<int>(unit.PORTA) : 102;
    const int portB = unit.PORTB > 0 ? static_cast<int>(unit.PORTB) : portA;
    config.port.net.PARANETADDR = unit.IPA.trimmed();
    config.port.net.PARANETADDRB = unit.IPB.trimmed();
    config.port.net.PARANETPORT = portA;
    config.binding = bindingOf(unit, nodeInfo);
    config.binding.portA = portA;
    config.binding.portB = portB;
    config.nodeAbFlag = nodeInfo != nullptr ? nodeInfo->abFlag : -1;
    config.commonAddress = static_cast<int>(unit.COMMADDR);
    config.slaveAddress = static_cast<int>(unit.COMMADDR);
    appendUnitPointsAndControls(index, unit, PortKind::Iec61850, &config);
    populateIec61850Unit(index, unit, QHash<QString, QString>(), &config);
    return config;
}

QVector<PortConfig> portConfigsOf(const config::ConfigSnapshot &snapshot,
                                  const SnapshotIndex &index, int portIndex, int timeoutMs)
{
    const acquire::CFGCOMMPORT &row = snapshot.ports.at(portIndex).row;
    const QHash<qint64, NodeDualInfo>::const_iterator nodeIt =
        index.nodesByAliaId.constFind(row.NODEALIAID);
    const NodeDualInfo *nodeInfo =
        nodeIt != index.nodesByAliaId.constEnd() ? &nodeIt.value() : nullptr;
    PortConfig base;
    base.port = commPortLinkOf(row);
    base.kind = portKindOf(row.PORTPROTOCOLID);
    base.deviceName = row.PORTNAME;
    base.binding = kNoBinding;
    base.nodeAbFlag = nodeInfo != nullptr ? nodeInfo->abFlag : -1;
    base.controlTimeoutMs = timeoutMs;
    // 规约参数先取库里端口的保留信息列（RESINFO 的「键=值」），本机 front.ini 的同名键随后覆盖。
    const QHash<QString, QString> resInfo = config::resInfoValues(row.RESINFO);
    const QString resDevA = resInfo.value(QStringLiteral("DEVICENAME")).trimmed();
    if (!resDevA.isEmpty()) {
        base.deviceName = resDevA;
    }
    const QString resDevB = resInfo.value(QStringLiteral("DEVICENAMEB")).trimmed();
    if (!resDevB.isEmpty()) {
        base.deviceNameB = resDevB;
    }
    applyIec104Keys(resInfo, &base.iec104);
    // Modbus 应答超时与重发次数：库里没有对应的列，缺省按规约和波特率算，RESINFO 的键覆盖
    // （用户 2026-11-23「修modebus」）。
    base.timeout = modbusTimeoutConfig(base.kind, base.port.serial.PARAASYNBAUD);
    applyModbusTimeoutKeys(resInfo, &base);
    applyControlSchedulerKeys(resInfo, &base);
    const QVector<const config::ConfigRow<RTUNITINFO> *> &units = index.unitsByPort.at(portIndex);
    QVector<PortConfig> out;
    if (units.isEmpty()) {
        if (nodeInfo != nullptr) {
            base.binding.bDoubleNet = nodeInfo->bDoubleNet;
            base.binding.doubleMainOrMainSlave = nodeInfo->doubleMainOrMainSlave;
            base.binding.card1YxId = nodeInfo->card1YxId;
            base.binding.card2YxId = nodeInfo->card2YxId;
        }
        out.append(base);
        return out;
    }
    // IEC 61850 每台装置都是独立 MMS 关联：同一逻辑端口下挂多台 61850 装置时，为每台拆出独立通道，
    // 第 1 台沿用原 PORTID，第 2 台起用 -(UNITID + 1)（与未挂端口的合成通道一致），避免静默丢弃第 2 台起装置。
    if (base.kind == PortKind::Iec61850) {
        for (int u = 0; u < units.size(); ++u) {
            const config::ConfigRow<RTUNITINFO> &unitItem = *units.at(u);
            const RTUNITINFO &unit = unitItem.row;
            PortConfig cfg = base;
            if (u > 0) {
                const qint64 synthId = syntheticIec61850PortId(unit.UNITID);
                cfg.port.PORTID = synthId;
                cfg.port.PORTLOGICID = base.port.PORTID;
            }
            if (!unitItem.isNull(QStringLiteral("POWERON")) && unit.POWERON == 0) {
                cfg.port.IFOPENED = 0;
            }
            cfg.binding = bindingOf(unit, nodeInfo);
            cfg.commonAddress = static_cast<int>(unit.COMMADDR);
            cfg.slaveAddress = static_cast<int>(unit.COMMADDR);
            if (unit.PORTA > 0) {
                cfg.port.net.PARANETPORT = static_cast<int>(unit.PORTA);
            } else if (cfg.port.net.PARANETPORT <= 0) {
                cfg.port.net.PARANETPORT = 102;
            }
            if (!unit.IPA.trimmed().isEmpty()) {
                cfg.port.net.PARANETADDR = unit.IPA.trimmed();
            }
            if (!unit.IPB.trimmed().isEmpty()) {
                cfg.port.net.PARANETADDRB = unit.IPB.trimmed();
            }
            if (cfg.binding.portA <= 0) {
                cfg.binding.portA = cfg.port.net.PARANETPORT;
            }
            if (cfg.binding.portB <= 0) {
                cfg.binding.portB = cfg.binding.portA;
            }
            appendUnitPointsAndControls(index, unit, PortKind::Iec61850, &cfg);
            populateIec61850Unit(index, unit, resInfo, &cfg);
            out.append(cfg);
        }
        return out;
    }

    const RTUNITINFO &primary = units.at(0)->row;
    base.binding = bindingOf(primary, nodeInfo);
    // 非 61850 网口（IEC 104 / Modbus TCP）：端口级 PARANETADDR/B 未填时，回退读取主装置 RTUNITINFO.IPA/IPB，
    // 消除组态界面填在装置表中却因端口地址为空无法建链的问题。
    if (protocol::isNetworkPortType(base.port.PORTTYPE)) {
        if (base.port.net.PARANETADDR.trimmed().isEmpty() && !primary.IPA.trimmed().isEmpty()) {
            base.port.net.PARANETADDR = primary.IPA.trimmed();
        }
        if (base.port.net.PARANETADDRB.trimmed().isEmpty() && !primary.IPB.trimmed().isEmpty()) {
            base.port.net.PARANETADDRB = primary.IPB.trimmed();
        }
        if (base.port.net.PARANETPORT <= 0 && primary.PORTA > 0) {
            base.port.net.PARANETPORT = static_cast<int>(primary.PORTA);
        }
        if (base.binding.portA <= 0) {
            base.binding.portA = base.port.net.PARANETPORT;
        }
        if (base.binding.portB <= 0) {
            base.binding.portB = base.binding.portA;
        }
    }
    base.commonAddress = static_cast<int>(primary.COMMADDR);
    base.slaveAddress = static_cast<int>(primary.COMMADDR);
    for (int u = 0; u < units.size(); ++u) {
        const RTUNITINFO &unit = units.at(u)->row;
        if (u > 0) {
            base.extraBindings.append(bindingOf(unit, nodeInfo));
        }
        appendUnitPointsAndControls(index, unit, base.kind, &base);
        if (isModbusKind(base.kind)) {
            populateModbusUnit(index, unit, row.RESINFO, &base);
        }
    }
    out.append(base);
    return out;
}

}  // namespace

ConfigPortSource::ConfigPortSource(const QString &dbIniPath, qint64 nodeAliaId)
    : m_dbIniPath(dbIniPath)
    , m_nodeAliaId(nodeAliaId)
{
}

void ConfigPortSource::setNodeAliaId(qint64 nodeAliaId)
{
    m_nodeAliaId = nodeAliaId;
}

qint64 ConfigPortSource::nodeAliaId() const
{
    return m_nodeAliaId;
}

bool ConfigPortSource::load(QVector<PortConfig> *ports, QString *error) const
{
    QVector<PortConfig> forwards;
    return loadChannels(ports, &forwards, error);
}

bool ConfigPortSource::buildChannelsFromSnapshot(arp::db::Database &db,
                                                 const config::ConfigSnapshot &snapshot,
                                                 qint64 nodeAliaId, QVector<PortConfig> *ports,
                                                 QVector<PortConfig> *forwards, QString *error)
{
    if (ports == nullptr || forwards == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("输出参数为空");
        }
        return false;
    }
    // 遥控确认超时取自 SYSINFOTABLE.OPERTIMEOUT（秒）；没有系统参数行时用缺省值。
    qint64 seconds = 0;
    const int timeoutMs = config::operateTimeoutSeconds(snapshot, &seconds)
        ? static_cast<int>(seconds * 1000)
        : kDefaultOperTimeoutMs;
    QHash<qint64, qint64> sectionNode;
    for (int i = 0; i < snapshot.sections.size(); ++i) {
        const acquire::CFGSECTION &sec = snapshot.sections.at(i).row;
        if (sec.SECTID > 0 && sec.NODEALIAID > 0) {
            sectionNode.insert(sec.SECTID, sec.NODEALIAID);
        }
    }
    const QHash<qint64, NodeDualInfo> nodeDualMap = loadNodeDualInfo(db);
    QSet<qint64> dualNetNodes;
    for (QHash<qint64, NodeDualInfo>::const_iterator it = nodeDualMap.constBegin();
         it != nodeDualMap.constEnd(); ++it) {
        if (it.value().bDoubleNet != 0) {
            dualNetNodes.insert(it.key());
        }
    }
    // 对上转发通道占用的端口及明确标为监控口（PORTUSAGE=0）或物理网口模板（PORTTYPE=0）的端口不按采集端口启动。
    QSet<qint64> dispatchPortIds;
    QVector<PortConfig> allForwards =
        dispatchForwardsOf(snapshot, timeoutMs, &dispatchPortIds, &dualNetNodes);
    QVector<PortConfig> filteredForwards;
    for (int i = 0; i < allForwards.size(); ++i) {
        const PortConfig &fwd = allForwards.at(i);
        if (nodeAliaId > 0 && fwd.port.NODEALIAID != nodeAliaId) {
            continue;
        }
        filteredForwards.append(fwd);
    }
    *forwards = filteredForwards;
    const QVector<int> unitPorts = unitPortsOf(snapshot);
    SnapshotIndex index = buildSnapshotIndex(snapshot, unitPorts);
    index.nodesByAliaId = nodeDualMap;
    QVector<PortConfig> result;
    QSet<qint64> mountedIec61850Units;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        const config::ConfigRow<acquire::CFGCOMMPORT> &item = snapshot.ports.at(i);
        if (dispatchPortIds.contains(item.row.PORTID)) {
            continue;
        }
        if (item.row.PORTTYPE == protocol::CommPortTypePhysicalNet) {
            continue;
        }
        if (!item.isNull(QStringLiteral("PORTUSAGE"))
            && item.row.PORTUSAGE == protocol::CommPortUsageMonitoring) {
            continue;
        }
        if (nodeAliaId > 0) {
            const qint64 portNode = item.row.NODEALIAID > 0
                ? item.row.NODEALIAID
                : sectionNode.value(item.row.SECTID, 0);
            if (portNode != nodeAliaId) {
                continue;
            }
        }
        const QVector<PortConfig> built = portConfigsOf(snapshot, index, i, timeoutMs);
        for (int b = 0; b < built.size(); ++b) {
            result.append(built.at(b));
            if (built.at(b).kind == PortKind::Iec61850 && built.at(b).iec61850.unitId > 0) {
                mountedIec61850Units.insert(built.at(b).iec61850.unitId);
            }
        }
    }
    // NS3000-S 61850 装置无需挂接 CFGCOMMPORT：对未挂端口且型号 UNITTYPE=6（或 PROTOCOL=61850）的
    // RTUNITINFO，以负 PORTID -(UNITID+1) 合成独立 61850 通道。
    for (int i = 0; i < snapshot.units.size(); ++i) {
        const config::ConfigRow<RTUNITINFO> &unitItem = snapshot.units.at(i);
        const RTUNITINFO &unit = unitItem.row;
        if (unitPorts.at(i) >= 0 || mountedIec61850Units.contains(unit.UNITID)) {
            continue;
        }
        if (nodeAliaId > 0 && unit.NODEALIAID != nodeAliaId) {
            continue;
        }
        const config::ConfigRow<CFGUNITMODEL> *model =
            index.modelsById.value(unit.UNITMODELID, nullptr);
        const bool is61850 = (model != nullptr && model->row.UNITTYPE == 6)
                             || unit.PROTOCOL == kProtocolIdIec61850;
        if (!is61850) {
            continue;
        }
        result.append(syntheticIec61850PortOf(index, unitItem, timeoutMs));
    }
    *ports = result;
    return true;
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
    return buildChannelsFromSnapshot(db, snapshot, m_nodeAliaId, ports, forwards, error);
}

QStringList ConfigPortSource::watchedTables() const
{
    // arp_config 的 ConfigLoader 还装画面、符号等表，前置不用，改了不必重装。
    static const char* const kTables[] = {
        "CFGCOMMPORT", "CFGSECTION", "RTNODEINFO", "RTUNITINFO", "RTANALOG", "RTDIGITAL",
        "RTCONTROL", "ARPSET", "RTPOWER", "SYSINFOTABLE", "CFGHOST", "CFGDIAODU", "CFGDIAODUSIG",
        "YCDDSCOPEMODEL", "CFGUNITMODEL", "LDTABLE61850", "RCBTABLE61850", "GOCBTABLE61850",
        "SGCBTABLE61850", "VARASSOCTABLE61850", "SOEASSOCTABLE61850"};
    QStringList tables;
    for (size_t i = 0; i < sizeof(kTables) / sizeof(kTables[0]); ++i) {
        tables << QLatin1String(kTables[i]);
    }
    tables << wfOnlyTables();
    return tables;
}

QStringList ConfigPortSource::wfOnlyTables() const
{
    // 日常挂牌/摘牌（HISSIGNDATA）及五防规则表变更不影响通讯端口配置，只触发轻量五防重载。
    static const char* const kWfTables[] = {
        "CFGSITE", "CFGBAY", "CFGEQUIP", "CFGSIGNMODEL", "SIGNDATA", "HISSIGNDATA",
        "CFGWFRULE", "CFGWFLINKDEFINE", "CFGWFEQUIPOPERTERM", "CFGWFDEFAULTOPERTERM",
        "CFGWFRULEWARNINGTYPE", "CFGWFSYSPARAM", "CFGWFTICKETTEMPLATEPARA", "WFHOSTCFG",
        "WFSIGMAP", "CFGWFEQUIPLOCK", "STDWFLOCKTYPE", "CFGWFKEYCOMMPARAM",
        "WFDEFAULTOPERTERM", "WFEQUIPOPERTERM", "WFEQUIPLOCK"};
    QStringList tables;
    for (size_t i = 0; i < sizeof(kWfTables) / sizeof(kWfTables[0]); ++i) {
        tables << QLatin1String(kWfTables[i]);
    }
    return tables;
}

QString ConfigPortSource::databaseIniPath() const
{
    return m_dbIniPath;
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
