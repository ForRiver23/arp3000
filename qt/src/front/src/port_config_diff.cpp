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
    out << qint32(config.points.size());
    for (int i = 0; i < config.points.size(); ++i) {
        const PointBinding& point = config.points.at(i);
        out << qint32(point.role) << qint32(point.pointId) << point.signalId
            << qint32(point.deviceAddress) << point.soeTransfer << qint32(point.analogForm)
            << point.fullScale << point.scaleFactor;
    }
    out << qint32(config.controls.size());
    for (int i = 0; i < config.controls.size(); ++i) {
        const ControlBinding& control = config.controls.at(i);
        out << control.ctrlSignalId << qint32(control.pointId) << qint32(control.tripPointId)
            << qint32(control.stopPointId) << qint32(control.deviceAddress);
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
    out << config.DIAODUID << config.forwardSubstituted << config.channelName;
    return bytes;
}

qint64 portKeyOf(const PortConfig& config)
{
    return config.DIAODUID > 0 ? config.DIAODUID : config.port.PORTID;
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
