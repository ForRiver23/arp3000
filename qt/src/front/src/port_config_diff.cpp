#include "arp/front/port_config_diff.h"

#include <QtCore/QDataStream>
#include <QtCore/QHash>
#include <QtCore/QIODevice>

namespace arp {
namespace front {

namespace {

void writeLink(QDataStream& out, const protocol::CommPortLink& port)
{
    out << port.PORTID << port.PORTLOGICID << qint32(port.IFOPENED) << qint32(port.PORTUSAGE)
        << port.NODEALIAID << port.SITEID << qint32(port.PORTINSECTID)
        << qint32(port.SLAVEPORTINSECTID) << qint32(port.MAINSLAVE) << qint32(port.PORTTYPE)
        << port.PORTPROTOCOLID << qint32(port.POLLINGINTV) << qint32(port.IDLEINTV);
    out << qint32(port.serial.PARAASYNMODE) << qint32(port.serial.PARAASYNBAUD)
        << qint32(port.serial.PARAASYNDATABIT) << qint32(port.serial.PARAASYNSTOPBIT)
        << qint32(port.serial.PARAASYNCHECKBIT);
    out << qint32(port.net.PARANETPORT) << port.net.useBackup << port.net.PARANETADDR
        << port.net.PARANETADDRB;
    out << qint32(port.can.PARACANMODE) << qint32(port.can.PARACANSPEED);
}

void writeBinding(QDataStream& out, const protocol::DualNetBinding& binding)
{
    out << qint32(binding.doubleNet) << qint32(binding.bDoubleNet)
        << qint32(binding.doubleMainOrMainSlave) << binding.protocolsId << binding.card1YxId
        << binding.card2YxId << binding.aYxId << binding.bYxId << binding.aChannelUsingYxId
        << binding.bChannelUsingYxId << qint32(binding.portA) << qint32(binding.portB);
}

}  // namespace

QByteArray portConfigFingerprint(const PortConfig& config)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setVersion(QDataStream::Qt_5_0);
    writeLink(out, config.port);
    writeBinding(out, config.binding);
    out << qint32(config.extraBindings.size());
    for (int i = 0; i < config.extraBindings.size(); ++i) {
        writeBinding(out, config.extraBindings.at(i));
    }
    out << config.nodeAbFlag;
    out << qint32(config.points.size());
    for (int i = 0; i < config.points.size(); ++i) {
        const PointBinding& point = config.points.at(i);
        out << qint32(point.role) << qint32(point.pointId) << point.signalId << point.unitId
            << qint32(point.unitPointNo) << qint32(point.deviceAddress) << point.soeTransfer
            << qint32(point.analogForm) << point.fullScale << point.scaleFactor << point.ycDeadband
            << qint32(point.modbusFunction) << qint32(point.modbusDataType)
            << qint32(point.modbusWordSwap) << qint32(point.modbusByteOrder)
            << point.modbusSignParam << point.analogScale << point.analogScope
            << point.analogTimesPara << point.analogAddPara << point.analogPtOrCt;
    }
    out << qint32(config.controls.size());
    for (int i = 0; i < config.controls.size(); ++i) {
        const ControlBinding& control = config.controls.at(i);
        out << control.ctrlSignalId << qint32(control.targetKind) << qint32(control.pointId)
            << qint32(control.tripPointId) << qint32(control.stopPointId)
            << qint32(control.deviceAddress) << control.unitId << qint32(control.unitPointNo)
            << qint32(control.controlType) << control.needCheckValue << control.virtualDevice
            << control.linkAnalogId << qint32(control.parallelControlNum)
            << qint32(control.parallelSetNum) << qint32(control.setpointType)
            << control.setpointSbo << control.dispatchFullScale << control.dispatchScaleFactor
            << control.analogScale << control.analogScope << control.analogTimesPara
            << control.analogAddPara << control.analogPtOrCt << qint32(control.modbusKind);
    }
    out << config.deviceName << config.deviceNameB << qint32(config.commonAddress)
        << qint32(config.slaveAddress);
    out << qint32(config.timeout.ackTimeoutMs) << qint32(config.timeout.retryLimit)
        << qint32(config.timeout.ackDelayMs) << qint32(config.timeout.idleTimeoutMs);
    out << qint32(config.controlTimeoutMs) << qint32(config.kind);
    const Iec104Options& iec104 = config.iec104;
    out << qint32(iec104.isolation) << qint32(iec104.giPeriodSec) << qint32(iec104.ciPeriodSec)
        << qint32(iec104.csPeriodSec) << qint32(iec104.qcc) << iec104.cp56Local
        << qint32(iec104.oneWayTimeoutSec);
    out << config.hostId << config.forwardTableNo << qint32(config.fullScaleCode)
        << config.allowedMasterIps << config.restrictMasterIps << config.controlEnableYxId
        << qint32(config.controlEnableYxState) << qint32(config.yxAddrBase)
        << qint32(config.ycAddrBase) << qint32(config.ymAddrBase) << qint32(config.ykAddrBase)
        << config.forwardSubstituted << config.forwardRequireSwitchSbo << config.channelName
        << qint32(config.modbusDigitalFunction) << qint32(config.modbusAnalogFunction)
        << qint32(config.modbusAnalogType) << config.modbusWordSwap
        << qint32(config.modbusByteOrder) << config.modbusBlockRead
        << qint32(config.modbusFrameIntervalMs) << qint32(config.modbusCsPeriodSec)
        << qint32(config.ctrlBurst) << qint32(config.pollGuardMs) << qint32(config.manualHoldMs)
        << qint32(config.ctrlQueueLimit) << qint32(config.defaultSetpointType)
        << config.defaultSetpointSbo;
    out << qint32(config.modbusUnits.size());
    for (int i = 0; i < config.modbusUnits.size(); ++i) {
        const ModbusUnitRuntime& mu = config.modbusUnits.at(i);
        out << mu.unitId << qint32(mu.slaveAddress) << mu.model.rawRules;
    }
    const Iec61850UnitConfig& u61850 = config.iec61850;
    out << u61850.unitId << u61850.modelId << u61850.iedName << u61850.serverName
        << qint32(u61850.aRcbNo) << qint32(u61850.bRcbNo) << qint32(u61850.keepaliveIntervalMs)
        << qint32(u61850.requestTimeoutMs) << qint32(u61850.rcbSilentTimeoutMs)
        << u61850.awaitCommandTermination << qint32(u61850.controlCheckBits) << u61850.entryIdDir
        << u61850.osi.localTsel << u61850.osi.remoteTsel
        << u61850.osi.localSsel << u61850.osi.remoteSsel << u61850.osi.localPsel
        << u61850.osi.remotePsel << u61850.osi.calledApTitle << qint32(u61850.osi.calledAeQualifier)
        << u61850.osi.callingApTitle << qint32(u61850.osi.callingAeQualifier)
        << qint32(u61850.rcbs.size());
    for (int i = 0; i < u61850.rcbs.size(); ++i) {
        const protocol::Iec61850RcbConfig& r = u61850.rcbs.at(i);
        out << r.ldName << r.rcbName << r.dataSetName << r.buffered << qint32(r.intgPdMs);
    }
    out << qint32(u61850.vars.size());
    for (int i = 0; i < u61850.vars.size(); ++i) {
        const Iec61850VarBinding& v = u61850.vars.at(i);
        out << v.scadaLinkId << qint32(v.appDataType) << qint32(v.mmsDataType) << v.mmsVarName
            << v.dataSetName << v.mmsLevel;
    }
    out << qint32(u61850.soes.size());
    for (int i = 0; i < u61850.soes.size(); ++i) {
        const Iec61850SoeBinding& s = u61850.soes.at(i);
        out << s.scadaLinkId << s.dataSetName << qint32(s.stateIdx) << s.stValLevel << s.qLevel
            << s.tLevel;
    }
    out << qint32(u61850.controls.size());
    for (int i = 0; i < u61850.controls.size(); ++i) {
        const Iec61850ControlBinding& c = u61850.controls.at(i);
        out << c.ctrlSignalId << qint32(c.targetKind) << c.mmsVarName << c.stopMmsVarName
            << qint32(c.controlType) << qint32(c.checkBits);
    }
    return bytes;
}

qint64 portKeyOf(const PortConfig& config)
{
    return config.hostId > 0 ? config.hostId : config.port.PORTID;
}

PortReloadPlan planPortReload(const QVector<PortConfig>& running, const QVector<PortConfig>& next)
{
    PortReloadPlan plan;
    QHash<qint64, QByteArray> before;
    for (int i = 0; i < running.size(); ++i) {
        before.insert(portKeyOf(running.at(i)), portConfigFingerprint(running.at(i)));
    }
    QHash<qint64, bool> kept;
    for (int i = 0; i < next.size(); ++i) {
        const qint64 key = portKeyOf(next.at(i));
        kept.insert(key, true);
        if (!before.contains(key)) {
            plan.added.append(key);
        } else if (before.value(key) != portConfigFingerprint(next.at(i))) {
            plan.changed.append(key);
        } else {
            plan.unchanged.append(key);
        }
    }
    for (int i = 0; i < running.size(); ++i) {
        const qint64 key = portKeyOf(running.at(i));
        if (!kept.contains(key)) {
            plan.removed.append(key);
        }
    }
    return plan;
}

}  // namespace front
}  // namespace arp
