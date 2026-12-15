#include "arp/front/fep_bundle.h"

#include "arp/config/comm_mount.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
#include "arp/core/binary_codec.h"
#include "arp/core/sealed_blob.h"
#include "arp/db/database.h"
#include "arp/front/config_port_source.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/capacity_plan.h"
#include "arp/wf/wf_config_loader.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>

#include <algorithm>
#include <cstring>

namespace arp {
namespace front {

namespace {

// 外层二进制加密认证容器魔数与内部二进制载荷前缀（与 arp_mod_rtdbmng 共享同一二进制契约）。
const char kBundleMagicBytes[8] = {'A', 'R', 'P', 'F', 'E', 'P', '2', '\0'};
const quint32 kInnerBinaryMagic = 0x41525042u;  // "ARPB"
const quint16 kInnerSchemaVersion = 2u;
const quint16 kSectionFlagWfTables = 0x0001u;
const quint32 kMaxVectorItems = 2000000u;

QByteArray bundleMagic()
{
    return QByteArray(kBundleMagicBytes, 8);
}

void writeDualNet(core::BinaryWriter& w, const protocol::DualNetBinding& b)
{
    w.writeI32(b.doubleNet);
    w.writeI32(b.bDoubleNet);
    w.writeI32(b.doubleMainOrMainSlave);
    w.writeI64(b.protocolsId);
    w.writeI64(b.card1YxId);
    w.writeI64(b.card2YxId);
    w.writeI64(b.aYxId);
    w.writeI64(b.bYxId);
    w.writeI64(b.aChannelUsingYxId);
    w.writeI64(b.bChannelUsingYxId);
    w.writeI32(b.portA);
    w.writeI32(b.portB);
}

bool readDualNet(core::BinaryReader& r, protocol::DualNetBinding* out)
{
    protocol::DualNetBinding b;
    r.readI32(&b.doubleNet);
    r.readI32(&b.bDoubleNet);
    r.readI32(&b.doubleMainOrMainSlave);
    r.readI64(&b.protocolsId);
    r.readI64(&b.card1YxId);
    r.readI64(&b.card2YxId);
    r.readI64(&b.aYxId);
    r.readI64(&b.bYxId);
    r.readI64(&b.aChannelUsingYxId);
    r.readI64(&b.bChannelUsingYxId);
    r.readI32(&b.portA);
    r.readI32(&b.portB);
    if (!r.ok()) {
        return false;
    }
    *out = b;
    return true;
}

void writeCommPortLink(core::BinaryWriter& w, const protocol::CommPortLink& p)
{
    w.writeI64(p.PORTID);
    w.writeI64(p.PORTLOGICID);
    w.writeI32(p.IFOPENED);
    w.writeI32(p.PORTUSAGE);
    w.writeI64(p.NODEALIAID);
    w.writeI64(p.SITEID);
    w.writeI32(p.PORTINSECTID);
    w.writeI32(p.SLAVEPORTINSECTID);
    w.writeI32(p.MAINSLAVE);
    w.writeI32(p.PORTTYPE);
    w.writeI64(p.PORTPROTOCOLID);
    w.writeI32(p.POLLINGINTV);
    w.writeI32(p.IDLEINTV);
    w.writeI32(p.serial.PARAASYNMODE);
    w.writeI32(p.serial.PARAASYNBAUD);
    w.writeI32(p.serial.PARAASYNDATABIT);
    w.writeI32(p.serial.PARAASYNSTOPBIT);
    w.writeI32(p.serial.PARAASYNCHECKBIT);
    w.writeI32(p.net.PARANETPORT);
    w.writeBool(p.net.useBackup);
    w.writeString(p.net.PARANETADDR);
    w.writeString(p.net.PARANETADDRB);
    w.writeI32(p.can.PARACANMODE);
    w.writeI32(p.can.PARACANSPEED);
}

bool readCommPortLink(core::BinaryReader& r, protocol::CommPortLink* out)
{
    protocol::CommPortLink p;
    r.readI64(&p.PORTID);
    r.readI64(&p.PORTLOGICID);
    r.readI32(&p.IFOPENED);
    r.readI32(&p.PORTUSAGE);
    r.readI64(&p.NODEALIAID);
    r.readI64(&p.SITEID);
    r.readI32(&p.PORTINSECTID);
    r.readI32(&p.SLAVEPORTINSECTID);
    r.readI32(&p.MAINSLAVE);
    r.readI32(&p.PORTTYPE);
    r.readI64(&p.PORTPROTOCOLID);
    r.readI32(&p.POLLINGINTV);
    r.readI32(&p.IDLEINTV);
    r.readI32(&p.serial.PARAASYNMODE);
    r.readI32(&p.serial.PARAASYNBAUD);
    r.readI32(&p.serial.PARAASYNDATABIT);
    r.readI32(&p.serial.PARAASYNSTOPBIT);
    r.readI32(&p.serial.PARAASYNCHECKBIT);
    r.readI32(&p.net.PARANETPORT);
    r.readBool(&p.net.useBackup);
    r.readString(&p.net.PARANETADDR);
    r.readString(&p.net.PARANETADDRB);
    r.readI32(&p.can.PARACANMODE);
    r.readI32(&p.can.PARACANSPEED);
    if (!r.ok()) {
        return false;
    }
    *out = p;
    return true;
}

void writePointBinding(core::BinaryWriter& w, const PointBinding& pt)
{
    w.writeI32(static_cast<qint32>(pt.role));
    w.writeI32(pt.pointId);
    w.writeI64(pt.signalId);
    w.writeI64(pt.unitId);
    w.writeI32(pt.unitPointNo);
    w.writeI32(pt.deviceAddress);
    w.writeBool(pt.soeTransfer);
    w.writeI32(static_cast<qint32>(pt.analogForm));
    w.writeDouble(pt.fullScale);
    w.writeDouble(pt.scaleFactor);
    w.writeDouble(pt.ycDeadband);
    w.writeI32(pt.modbusFunction);
    w.writeI32(static_cast<qint32>(pt.modbusDataType));
    w.writeI32(pt.modbusWordSwap);
    w.writeI32(pt.modbusByteOrder);
    w.writeU32(pt.modbusSignParam);
    w.writeDouble(pt.analogScale);
    w.writeDouble(pt.analogScope);
    w.writeDouble(pt.analogTimesPara);
    w.writeDouble(pt.analogAddPara);
    w.writeDouble(pt.analogPtOrCt);
}

bool readPointBinding(core::BinaryReader& r, PointBinding* out)
{
    PointBinding pt;
    qint32 role = 0;
    qint32 analogForm = 0;
    qint32 modbusDataType = 0;
    r.readI32(&role);
    r.readI32(&pt.pointId);
    r.readI64(&pt.signalId);
    r.readI64(&pt.unitId);
    r.readI32(&pt.unitPointNo);
    r.readI32(&pt.deviceAddress);
    r.readBool(&pt.soeTransfer);
    r.readI32(&analogForm);
    r.readDouble(&pt.fullScale);
    r.readDouble(&pt.scaleFactor);
    r.readDouble(&pt.ycDeadband);
    r.readI32(&pt.modbusFunction);
    r.readI32(&modbusDataType);
    r.readI32(&pt.modbusWordSwap);
    r.readI32(&pt.modbusByteOrder);
    r.readU32(&pt.modbusSignParam);
    r.readDouble(&pt.analogScale);
    r.readDouble(&pt.analogScope);
    r.readDouble(&pt.analogTimesPara);
    r.readDouble(&pt.analogAddPara);
    r.readDouble(&pt.analogPtOrCt);
    if (!r.ok()) {
        return false;
    }
    pt.role = static_cast<protocol::PointRole>(role);
    pt.analogForm = static_cast<AnalogForm>(analogForm);
    pt.modbusDataType = static_cast<ModbusDataType>(modbusDataType);
    *out = pt;
    return true;
}

void writeControlBinding(core::BinaryWriter& w, const ControlBinding& cb)
{
    w.writeI64(cb.ctrlSignalId);
    w.writeI32(cb.targetKind);
    w.writeI32(cb.pointId);
    w.writeI32(cb.tripPointId);
    w.writeI32(cb.stopPointId);
    w.writeI32(cb.deviceAddress);
    w.writeI64(cb.unitId);
    w.writeI32(cb.unitPointNo);
    w.writeI32(cb.controlType);
    w.writeBool(cb.needCheckValue);
    w.writeBool(cb.virtualDevice);
    w.writeI64(cb.linkAnalogId);
    w.writeI32(cb.parallelControlNum);
    w.writeI32(cb.parallelSetNum);
    w.writeI32(cb.setpointType);
    w.writeBool(cb.setpointSbo);
    w.writeDouble(cb.dispatchFullScale);
    w.writeDouble(cb.dispatchScaleFactor);
    w.writeDouble(cb.analogScale);
    w.writeDouble(cb.analogScope);
    w.writeDouble(cb.analogTimesPara);
    w.writeDouble(cb.analogAddPara);
    w.writeDouble(cb.analogPtOrCt);
    w.writeU8(static_cast<quint8>(cb.modbusKind));
    if (cb.modbusKind == ModbusControlKind::Yk) {
        w.writeU8(cb.ykRule.functionCode);
        w.writeU16(cb.ykRule.regAddr);
        w.writeU16(cb.ykRule.count);
        w.writeU16(cb.ykRule.deviceIndex);
        w.writeU16(cb.ykRule.onValue);
        w.writeU16(cb.ykRule.offValue);
        w.writeU16(cb.ykRule.onAddrOffset);
        w.writeU16(cb.ykRule.offAddrOffset);
        w.writeU32(cb.ykRule.selectMode);
    } else if (cb.modbusKind == ModbusControlKind::Ykb) {
        w.writeU8(cb.ykbRule.functionCode);
        w.writeU16(cb.ykbRule.regAddr);
        w.writeU16(cb.ykbRule.deviceIndex);
        w.writeU16(cb.ykbRule.bitOffset);
        w.writeU8(cb.ykbRule.bitWidth);
        w.writeBool(cb.ykbRule.directValueMode);
        w.writeU16(cb.ykbRule.onValue);
        w.writeU16(cb.ykbRule.offValue);
        w.writeU16(cb.ykbRule.onAddrOffset);
        w.writeU16(cb.ykbRule.offAddrOffset);
        w.writeU32(cb.ykbRule.selectMode);
    } else if (cb.modbusKind == ModbusControlKind::Yt) {
        w.writeU8(cb.ytRule.functionCode);
        w.writeU16(cb.ytRule.regAddr);
        w.writeU16(cb.ytRule.count);
        w.writeU16(cb.ytRule.deviceIndex);
        w.writeI32(static_cast<qint32>(cb.ytRule.dataType));
        w.writeI32(static_cast<qint32>(cb.ytRule.byteOrder));
    } else if (cb.modbusKind == ModbusControlKind::Ytb) {
        w.writeU8(cb.ytbRule.functionCode);
        w.writeU16(cb.ytbRule.regAddr);
        w.writeU16(cb.ytbRule.deviceIndex);
        w.writeU16(cb.ytbRule.bitOffset);
        w.writeU8(cb.ytbRule.bitWidth);
        w.writeU8(cb.ytbRule.dataType);
        w.writeU32(cb.ytbRule.maxValue);
    }
}

bool readControlBinding(core::BinaryReader& r, ControlBinding* out)
{
    ControlBinding cb;
    quint8 modbusKind = 0;
    r.readI64(&cb.ctrlSignalId);
    r.readI32(&cb.targetKind);
    r.readI32(&cb.pointId);
    r.readI32(&cb.tripPointId);
    r.readI32(&cb.stopPointId);
    r.readI32(&cb.deviceAddress);
    r.readI64(&cb.unitId);
    r.readI32(&cb.unitPointNo);
    r.readI32(&cb.controlType);
    r.readBool(&cb.needCheckValue);
    r.readBool(&cb.virtualDevice);
    r.readI64(&cb.linkAnalogId);
    r.readI32(&cb.parallelControlNum);
    r.readI32(&cb.parallelSetNum);
    r.readI32(&cb.setpointType);
    r.readBool(&cb.setpointSbo);
    r.readDouble(&cb.dispatchFullScale);
    r.readDouble(&cb.dispatchScaleFactor);
    r.readDouble(&cb.analogScale);
    r.readDouble(&cb.analogScope);
    r.readDouble(&cb.analogTimesPara);
    r.readDouble(&cb.analogAddPara);
    r.readDouble(&cb.analogPtOrCt);
    r.readU8(&modbusKind);
    if (!r.ok()) {
        return false;
    }
    cb.modbusKind = static_cast<ModbusControlKind>(modbusKind);
    if (cb.modbusKind == ModbusControlKind::Yk) {
        r.readU8(&cb.ykRule.functionCode);
        r.readU16(&cb.ykRule.regAddr);
        r.readU16(&cb.ykRule.count);
        r.readU16(&cb.ykRule.deviceIndex);
        r.readU16(&cb.ykRule.onValue);
        r.readU16(&cb.ykRule.offValue);
        r.readU16(&cb.ykRule.onAddrOffset);
        r.readU16(&cb.ykRule.offAddrOffset);
        r.readU32(&cb.ykRule.selectMode);
    } else if (cb.modbusKind == ModbusControlKind::Ykb) {
        r.readU8(&cb.ykbRule.functionCode);
        r.readU16(&cb.ykbRule.regAddr);
        r.readU16(&cb.ykbRule.deviceIndex);
        r.readU16(&cb.ykbRule.bitOffset);
        r.readU8(&cb.ykbRule.bitWidth);
        r.readBool(&cb.ykbRule.directValueMode);
        r.readU16(&cb.ykbRule.onValue);
        r.readU16(&cb.ykbRule.offValue);
        r.readU16(&cb.ykbRule.onAddrOffset);
        r.readU16(&cb.ykbRule.offAddrOffset);
        r.readU32(&cb.ykbRule.selectMode);
    } else if (cb.modbusKind == ModbusControlKind::Yt) {
        qint32 dt = 0;
        qint32 bo = 0;
        r.readU8(&cb.ytRule.functionCode);
        r.readU16(&cb.ytRule.regAddr);
        r.readU16(&cb.ytRule.count);
        r.readU16(&cb.ytRule.deviceIndex);
        r.readI32(&dt);
        r.readI32(&bo);
        cb.ytRule.dataType = static_cast<protocol::ModbusYtType>(dt);
        cb.ytRule.byteOrder = static_cast<protocol::ModbusByteOrder>(bo);
    } else if (cb.modbusKind == ModbusControlKind::Ytb) {
        r.readU8(&cb.ytbRule.functionCode);
        r.readU16(&cb.ytbRule.regAddr);
        r.readU16(&cb.ytbRule.deviceIndex);
        r.readU16(&cb.ytbRule.bitOffset);
        r.readU8(&cb.ytbRule.bitWidth);
        r.readU8(&cb.ytbRule.dataType);
        r.readU32(&cb.ytbRule.maxValue);
    } else if (cb.modbusKind != ModbusControlKind::Legacy) {
        r.fail();
        return false;
    }
    if (!r.ok()) {
        return false;
    }
    *out = cb;
    return true;
}

void writeIec61850(core::BinaryWriter& w, const Iec61850UnitConfig& u)
{
    w.writeI64(u.unitId);
    w.writeI64(u.modelId);
    w.writeString(u.iedName);
    w.writeString(u.serverName);
    w.writeI32(u.aRcbNo);
    w.writeI32(u.bRcbNo);
    w.writeI32(u.keepaliveIntervalMs);
    w.writeI32(u.requestTimeoutMs);
    w.writeI32(u.rcbSilentTimeoutMs);
    w.writeBool(u.awaitCommandTermination);
    w.writeI32(static_cast<qint32>(u.controlCheckBits));
    w.writeString(u.entryIdDir);

    w.writeBytes(u.osi.localTsel);
    w.writeBytes(u.osi.remoteTsel);
    w.writeBytes(u.osi.localSsel);
    w.writeBytes(u.osi.remoteSsel);
    w.writeBytes(u.osi.localPsel);
    w.writeBytes(u.osi.remotePsel);
    w.writeU32(static_cast<quint32>(u.osi.calledApTitle.size()));
    for (int i = 0; i < u.osi.calledApTitle.size(); ++i) {
        w.writeU32(u.osi.calledApTitle.at(i));
    }
    w.writeU32(u.osi.calledAeQualifier);
    w.writeU32(static_cast<quint32>(u.osi.callingApTitle.size()));
    for (int i = 0; i < u.osi.callingApTitle.size(); ++i) {
        w.writeU32(u.osi.callingApTitle.at(i));
    }
    w.writeU32(u.osi.callingAeQualifier);

    w.writeU32(static_cast<quint32>(u.rcbs.size()));
    for (int i = 0; i < u.rcbs.size(); ++i) {
        const protocol::Iec61850RcbConfig& rcb = u.rcbs.at(i);
        w.writeString(rcb.ldName);
        w.writeString(rcb.rcbName);
        w.writeString(rcb.dataSetName);
        w.writeBool(rcb.buffered);
        w.writeI32(rcb.intgPdMs);
    }

    w.writeU32(static_cast<quint32>(u.vars.size()));
    for (int i = 0; i < u.vars.size(); ++i) {
        const Iec61850VarBinding& vb = u.vars.at(i);
        w.writeI64(vb.scadaLinkId);
        w.writeI32(vb.appDataType);
        w.writeI32(vb.mmsDataType);
        w.writeString(vb.mmsVarName);
        w.writeString(vb.dataSetName);
        w.writeString(vb.mmsLevel);
    }

    w.writeU32(static_cast<quint32>(u.soes.size()));
    for (int i = 0; i < u.soes.size(); ++i) {
        const Iec61850SoeBinding& sb = u.soes.at(i);
        w.writeI64(sb.scadaLinkId);
        w.writeString(sb.dataSetName);
        w.writeI32(sb.stateIdx);
        w.writeString(sb.stValLevel);
        w.writeString(sb.qLevel);
        w.writeString(sb.tLevel);
    }

    w.writeU32(static_cast<quint32>(u.controls.size()));
    for (int i = 0; i < u.controls.size(); ++i) {
        const Iec61850ControlBinding& cb = u.controls.at(i);
        w.writeI64(cb.ctrlSignalId);
        w.writeI32(cb.targetKind);
        w.writeString(cb.mmsVarName);
        w.writeString(cb.stopMmsVarName);
        w.writeI32(cb.controlType);
        w.writeI32(cb.checkBits);
    }
}

bool readIec61850(core::BinaryReader& r, Iec61850UnitConfig* out)
{
    Iec61850UnitConfig u;
    r.readI64(&u.unitId);
    r.readI64(&u.modelId);
    r.readString(&u.iedName);
    r.readString(&u.serverName);
    r.readI32(&u.aRcbNo);
    r.readI32(&u.bRcbNo);
    r.readI32(&u.keepaliveIntervalMs);
    r.readI32(&u.requestTimeoutMs);
    r.readI32(&u.rcbSilentTimeoutMs);
    r.readBool(&u.awaitCommandTermination);
    qint32 checkBits = 0;
    r.readI32(&checkBits);
    u.controlCheckBits = static_cast<quint8>(checkBits & 0x03);
    r.readString(&u.entryIdDir);

    r.readBytes(256u, &u.osi.localTsel);
    r.readBytes(256u, &u.osi.remoteTsel);
    r.readBytes(256u, &u.osi.localSsel);
    r.readBytes(256u, &u.osi.remoteSsel);
    r.readBytes(256u, &u.osi.localPsel);
    r.readBytes(256u, &u.osi.remotePsel);
    quint32 oidCount = 0;
    if (!r.readCount(64u, 4, &oidCount)) {
        return false;
    }
    u.osi.calledApTitle.clear();
    u.osi.calledApTitle.reserve(static_cast<int>(oidCount));
    for (quint32 i = 0; i < oidCount; ++i) {
        quint32 arc = 0;
        r.readU32(&arc);
        u.osi.calledApTitle.append(arc);
    }
    r.readU32(&u.osi.calledAeQualifier);
    if (!r.readCount(64u, 4, &oidCount)) {
        return false;
    }
    u.osi.callingApTitle.clear();
    u.osi.callingApTitle.reserve(static_cast<int>(oidCount));
    for (quint32 i = 0; i < oidCount; ++i) {
        quint32 arc = 0;
        r.readU32(&arc);
        u.osi.callingApTitle.append(arc);
    }
    r.readU32(&u.osi.callingAeQualifier);
    if (!r.ok()) {
        return false;
    }

    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 17, &count)) {
        return false;
    }
    u.rcbs.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        protocol::Iec61850RcbConfig cfg;
        r.readString(&cfg.ldName);
        r.readString(&cfg.rcbName);
        r.readString(&cfg.dataSetName);
        r.readBool(&cfg.buffered);
        r.readI32(&cfg.intgPdMs);
        if (!r.ok()) {
            return false;
        }
        u.rcbs.append(cfg);
    }

    if (!r.readCount(kMaxVectorItems, 28, &count)) {
        return false;
    }
    u.vars.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        Iec61850VarBinding vb;
        r.readI64(&vb.scadaLinkId);
        r.readI32(&vb.appDataType);
        r.readI32(&vb.mmsDataType);
        r.readString(&vb.mmsVarName);
        r.readString(&vb.dataSetName);
        r.readString(&vb.mmsLevel);
        if (!r.ok()) {
            return false;
        }
        u.vars.append(vb);
    }

    if (!r.readCount(kMaxVectorItems, 28, &count)) {
        return false;
    }
    u.soes.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        Iec61850SoeBinding sb;
        r.readI64(&sb.scadaLinkId);
        r.readString(&sb.dataSetName);
        r.readI32(&sb.stateIdx);
        r.readString(&sb.stValLevel);
        r.readString(&sb.qLevel);
        r.readString(&sb.tLevel);
        if (!r.ok()) {
            return false;
        }
        u.soes.append(sb);
    }

    if (!r.readCount(kMaxVectorItems, 24, &count)) {
        return false;
    }
    u.controls.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        Iec61850ControlBinding cb;
        r.readI64(&cb.ctrlSignalId);
        r.readI32(&cb.targetKind);
        r.readString(&cb.mmsVarName);
        r.readString(&cb.stopMmsVarName);
        r.readI32(&cb.controlType);
        r.readI32(&cb.checkBits);
        if (!r.ok()) {
            return false;
        }
        u.controls.append(cb);
    }

    *out = u;
    return true;
}

void writePortConfig(core::BinaryWriter& w, const PortConfig& cfg)
{
    w.writeI32(static_cast<qint32>(cfg.kind));
    writeCommPortLink(w, cfg.port);
    writeDualNet(w, cfg.binding);
    w.writeU32(static_cast<quint32>(cfg.extraBindings.size()));
    for (int i = 0; i < cfg.extraBindings.size(); ++i) {
        writeDualNet(w, cfg.extraBindings.at(i));
    }
    w.writeI64(cfg.nodeAbFlag);
    w.writeString(cfg.deviceName);
    w.writeString(cfg.deviceNameB);
    w.writeI32(cfg.commonAddress);
    w.writeI32(cfg.slaveAddress);
    w.writeI32(cfg.timeout.ackTimeoutMs);
    w.writeI32(cfg.timeout.ackDelayMs);
    w.writeI32(cfg.timeout.idleTimeoutMs);
    w.writeI32(cfg.timeout.retryLimit);
    w.writeI32(cfg.controlTimeoutMs);

    w.writeI32(static_cast<qint32>(cfg.iec104.isolation));
    w.writeI32(cfg.iec104.giPeriodSec);
    w.writeI32(cfg.iec104.ciPeriodSec);
    w.writeI32(cfg.iec104.csPeriodSec);
    w.writeI32(cfg.iec104.qcc);
    w.writeBool(cfg.iec104.cp56Local);
    w.writeI32(cfg.iec104.oneWayTimeoutSec);

    const bool has61850 = (cfg.kind == PortKind::Iec61850 || cfg.iec61850.unitId != 0);
    w.writeBool(has61850);
    if (has61850) {
        writeIec61850(w, cfg.iec61850);
    }

    w.writeI64(cfg.hostId);
    w.writeI64(cfg.forwardTableNo);
    w.writeI32(cfg.fullScaleCode);
    w.writeStringList(cfg.allowedMasterIps);
    w.writeBool(cfg.restrictMasterIps);
    w.writeI64(cfg.controlEnableYxId);
    w.writeI32(cfg.controlEnableYxState);
    w.writeI32(cfg.yxAddrBase);
    w.writeI32(cfg.ycAddrBase);
    w.writeI32(cfg.ymAddrBase);
    w.writeI32(cfg.ykAddrBase);
    w.writeBool(cfg.forwardSubstituted);
    w.writeBool(cfg.forwardRequireSwitchSbo);
    w.writeString(cfg.channelName);

    w.writeI32(cfg.modbusDigitalFunction);
    w.writeI32(cfg.modbusAnalogFunction);
    w.writeI32(static_cast<qint32>(cfg.modbusAnalogType));
    w.writeBool(cfg.modbusWordSwap);
    w.writeI32(static_cast<qint32>(cfg.modbusByteOrder));
    w.writeBool(cfg.modbusBlockRead);
    w.writeI32(cfg.modbusFrameIntervalMs);
    w.writeI32(cfg.modbusCsPeriodSec);
    w.writeU32(static_cast<quint32>(cfg.modbusUnits.size()));
    for (int i = 0; i < cfg.modbusUnits.size(); ++i) {
        const ModbusUnitRuntime& u = cfg.modbusUnits.at(i);
        w.writeI64(u.unitId);
        w.writeI32(u.slaveAddress);
        w.writeStringList(u.model.rawRules);
    }

    w.writeI32(cfg.ctrlBurst);
    w.writeI32(cfg.pollGuardMs);
    w.writeI32(cfg.manualHoldMs);
    w.writeI32(cfg.ctrlQueueLimit);
    w.writeI32(cfg.defaultSetpointType);
    w.writeBool(cfg.defaultSetpointSbo);

    w.writeU32(static_cast<quint32>(cfg.points.size()));
    for (int i = 0; i < cfg.points.size(); ++i) {
        writePointBinding(w, cfg.points.at(i));
    }
    w.writeU32(static_cast<quint32>(cfg.controls.size()));
    for (int i = 0; i < cfg.controls.size(); ++i) {
        writeControlBinding(w, cfg.controls.at(i));
    }
}

bool readPortConfig(core::BinaryReader& r, PortConfig* out)
{
    PortConfig cfg;
    qint32 kind = 0;
    r.readI32(&kind);
    cfg.kind = static_cast<PortKind>(kind);
    if (!readCommPortLink(r, &cfg.port) || !readDualNet(r, &cfg.binding)) {
        return false;
    }

    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 68, &count)) {
        return false;
    }
    cfg.extraBindings.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        protocol::DualNetBinding extra;
        if (!readDualNet(r, &extra)) {
            return false;
        }
        cfg.extraBindings.append(extra);
    }

    r.readI64(&cfg.nodeAbFlag);
    r.readString(&cfg.deviceName);
    r.readString(&cfg.deviceNameB);
    r.readI32(&cfg.commonAddress);
    r.readI32(&cfg.slaveAddress);
    r.readI32(&cfg.timeout.ackTimeoutMs);
    r.readI32(&cfg.timeout.ackDelayMs);
    r.readI32(&cfg.timeout.idleTimeoutMs);
    r.readI32(&cfg.timeout.retryLimit);
    r.readI32(&cfg.controlTimeoutMs);

    qint32 iso = 0;
    r.readI32(&iso);
    cfg.iec104.isolation = static_cast<Isolation>(iso);
    r.readI32(&cfg.iec104.giPeriodSec);
    r.readI32(&cfg.iec104.ciPeriodSec);
    r.readI32(&cfg.iec104.csPeriodSec);
    r.readI32(&cfg.iec104.qcc);
    r.readBool(&cfg.iec104.cp56Local);
    r.readI32(&cfg.iec104.oneWayTimeoutSec);

    bool has61850 = false;
    r.readBool(&has61850);
    if (!r.ok()) {
        return false;
    }
    if (has61850 && !readIec61850(r, &cfg.iec61850)) {
        return false;
    }

    r.readI64(&cfg.hostId);
    r.readI64(&cfg.forwardTableNo);
    r.readI32(&cfg.fullScaleCode);
    r.readStringList(&cfg.allowedMasterIps);
    r.readBool(&cfg.restrictMasterIps);
    r.readI64(&cfg.controlEnableYxId);
    r.readI32(&cfg.controlEnableYxState);
    r.readI32(&cfg.yxAddrBase);
    r.readI32(&cfg.ycAddrBase);
    r.readI32(&cfg.ymAddrBase);
    r.readI32(&cfg.ykAddrBase);
    r.readBool(&cfg.forwardSubstituted);
    r.readBool(&cfg.forwardRequireSwitchSbo);
    r.readString(&cfg.channelName);

    qint32 mbAnaType = 0;
    qint32 mbByteOrder = 0;
    r.readI32(&cfg.modbusDigitalFunction);
    r.readI32(&cfg.modbusAnalogFunction);
    r.readI32(&mbAnaType);
    r.readBool(&cfg.modbusWordSwap);
    r.readI32(&mbByteOrder);
    r.readBool(&cfg.modbusBlockRead);
    r.readI32(&cfg.modbusFrameIntervalMs);
    r.readI32(&cfg.modbusCsPeriodSec);
    cfg.modbusAnalogType = static_cast<ModbusDataType>(mbAnaType);
    cfg.modbusByteOrder = static_cast<protocol::ModbusByteOrder>(mbByteOrder);

    if (!r.readCount(kMaxVectorItems, 16, &count)) {
        return false;
    }
    cfg.modbusUnits.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        ModbusUnitRuntime rt;
        QStringList rules;
        r.readI64(&rt.unitId);
        r.readI32(&rt.slaveAddress);
        r.readStringList(&rules);
        if (!r.ok()) {
            return false;
        }
        if (!rules.isEmpty()) {
            protocol::parseModbusModelText(rules.join(QLatin1Char(';')), &rt.model, false);
        }
        cfg.modbusUnits.append(rt);
    }

    r.readI32(&cfg.ctrlBurst);
    r.readI32(&cfg.pollGuardMs);
    r.readI32(&cfg.manualHoldMs);
    r.readI32(&cfg.ctrlQueueLimit);
    r.readI32(&cfg.defaultSetpointType);
    r.readBool(&cfg.defaultSetpointSbo);
    if (!r.ok()) {
        return false;
    }

    if (!r.readCount(kMaxVectorItems, 100, &count)) {
        return false;
    }
    cfg.points.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        PointBinding pt;
        if (!readPointBinding(r, &pt)) {
            return false;
        }
        cfg.points.append(pt);
    }

    if (!r.readCount(kMaxVectorItems, 100, &count)) {
        return false;
    }
    cfg.controls.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        ControlBinding cb;
        if (!readControlBinding(r, &cb)) {
            return false;
        }
        cfg.controls.append(cb);
    }

    *out = cfg;
    return true;
}

void writeWfTables(core::BinaryWriter& w, const wf::WfTables& wf)
{
    w.writeBool(!wf.sysInfo.isEmpty());
    if (!wf.sysInfo.isEmpty()) {
        const arp::SYSINFOTABLE& s = wf.sysInfo.first();
        w.writeI64(s.ISWFEXIST);
        w.writeI64(s.WFLOCK);
        w.writeI64(s.WFTYPE);
        w.writeI64(s.OPERTIMEOUT);
    }
    w.writeBool(!wf.sysParams.isEmpty());
    if (!wf.sysParams.isEmpty()) {
        const arp::CFGWFSYSPARAM& p = wf.sysParams.first();
        w.writeI64(p.ID);
        w.writeI64(p.ISWFFORCEDINTO);
    }

    w.writeU32(static_cast<quint32>(wf.rules.size()));
    for (int i = 0; i < wf.rules.size(); ++i) {
        const arp::CFGWFRULE& r = wf.rules.at(i);
        w.writeI64(r.ID);
        w.writeI64(r.RULEID);
        w.writeI64(r.SITEID);
        w.writeString(r.WFEQUIPSN);
        w.writeI64(r.RULETYPE);
        w.writeString(r.WFEXP);
        w.writeI64(r.VALID);
    }

    w.writeU32(static_cast<quint32>(wf.warningTypes.size()));
    for (int i = 0; i < wf.warningTypes.size(); ++i) {
        const arp::CFGWFRULEWARNINGTYPE& wt = wf.warningTypes.at(i);
        w.writeI64(wt.WARNINGCODE);
        w.writeString(wt.WARNINGINFO);
    }

    w.writeU32(static_cast<quint32>(wf.bays.size()));
    for (int i = 0; i < wf.bays.size(); ++i) {
        const arp::CFGBAY& b = wf.bays.at(i);
        w.writeI64(b.BAYID);
        w.writeI64(b.SITEID);
        w.writeString(b.BAYNAME);
        w.writeI64(b.BAYWFLOCKYXID);
    }

    w.writeU32(static_cast<quint32>(wf.equips.size()));
    for (int i = 0; i < wf.equips.size(); ++i) {
        const arp::CFGEQUIP& e = wf.equips.at(i);
        w.writeI64(e.EQUIPID);
        w.writeI64(e.BAYID);
        w.writeString(e.EQUIPNAME);
        w.writeString(e.WFEQUIPSN);
    }

    w.writeU32(static_cast<quint32>(wf.digitals.size()));
    for (int i = 0; i < wf.digitals.size(); ++i) {
        const arp::RTDIGITAL& d = wf.digitals.at(i);
        w.writeI64(d.YXSIGNALID);
        w.writeI64(d.EQUIPID);
        w.writeI64(d.LINKCTRLID);
    }

    w.writeU32(static_cast<quint32>(wf.controls.size()));
    for (int i = 0; i < wf.controls.size(); ++i) {
        const arp::RTCONTROL& c = wf.controls.at(i);
        w.writeI64(c.CTRLSIGNALID);
        w.writeString(c.CTRLSIGNALNAME);
        w.writeI64(c.SITEID);
        w.writeI64(c.BAYID);
        w.writeI64(c.EQUIPID);
        w.writeI64(c.NEEDWFCHECK);
        w.writeI64(c.CLOSERULEID);
        w.writeI64(c.TRIPRULEID);
    }

    w.writeU32(static_cast<quint32>(wf.signModels.size()));
    for (int i = 0; i < wf.signModels.size(); ++i) {
        const arp::CFGSIGNMODEL& sm = wf.signModels.at(i);
        w.writeI64(sm.SIGNID);
        w.writeString(sm.SIGNNAME);
        w.writeI64(sm.BANOBJECT);
        w.writeI64(sm.BANTYPE);
    }

    w.writeU32(static_cast<quint32>(wf.activeSigns.size()));
    for (int i = 0; i < wf.activeSigns.size(); ++i) {
        const arp::HISSIGNDATA& as = wf.activeSigns.at(i);
        w.writeI64(as.ID);
        w.writeI64(as.MODELID);
        w.writeI64(as.EQUIPID);
        w.writeString(as.CREATEPERSON);
        w.writeI64(as.SIGNONLINE);
    }
}

bool readWfTables(core::BinaryReader& r, wf::WfTables* out)
{
    wf::WfTables wf;
    bool hasSysInfo = false;
    r.readBool(&hasSysInfo);
    if (!r.ok()) {
        return false;
    }
    if (hasSysInfo) {
        arp::SYSINFOTABLE s;
        r.readI64(&s.ISWFEXIST);
        r.readI64(&s.WFLOCK);
        r.readI64(&s.WFTYPE);
        r.readI64(&s.OPERTIMEOUT);
        if (!r.ok()) {
            return false;
        }
        wf.sysInfo.append(s);
    }

    bool hasSysParam = false;
    r.readBool(&hasSysParam);
    if (!r.ok()) {
        return false;
    }
    if (hasSysParam) {
        arp::CFGWFSYSPARAM p;
        r.readI64(&p.ID);
        r.readI64(&p.ISWFFORCEDINTO);
        if (!r.ok()) {
            return false;
        }
        wf.sysParams.append(p);
    }

    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 48, &count)) {
        return false;
    }
    wf.rules.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::CFGWFRULE row;
        r.readI64(&row.ID);
        r.readI64(&row.RULEID);
        r.readI64(&row.SITEID);
        r.readString(&row.WFEQUIPSN);
        r.readI64(&row.RULETYPE);
        r.readString(&row.WFEXP);
        r.readI64(&row.VALID);
        if (!r.ok()) {
            return false;
        }
        wf.rules.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 12, &count)) {
        return false;
    }
    wf.warningTypes.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::CFGWFRULEWARNINGTYPE row;
        r.readI64(&row.WARNINGCODE);
        r.readString(&row.WARNINGINFO);
        if (!r.ok()) {
            return false;
        }
        wf.warningTypes.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 28, &count)) {
        return false;
    }
    wf.bays.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::CFGBAY row;
        r.readI64(&row.BAYID);
        r.readI64(&row.SITEID);
        r.readString(&row.BAYNAME);
        r.readI64(&row.BAYWFLOCKYXID);
        if (!r.ok()) {
            return false;
        }
        wf.bays.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 24, &count)) {
        return false;
    }
    wf.equips.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::CFGEQUIP row;
        r.readI64(&row.EQUIPID);
        r.readI64(&row.BAYID);
        r.readString(&row.EQUIPNAME);
        r.readString(&row.WFEQUIPSN);
        if (!r.ok()) {
            return false;
        }
        wf.equips.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 24, &count)) {
        return false;
    }
    wf.digitals.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::RTDIGITAL row;
        r.readI64(&row.YXSIGNALID);
        r.readI64(&row.EQUIPID);
        r.readI64(&row.LINKCTRLID);
        if (!r.ok()) {
            return false;
        }
        wf.digitals.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 60, &count)) {
        return false;
    }
    wf.controls.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::RTCONTROL row;
        r.readI64(&row.CTRLSIGNALID);
        r.readString(&row.CTRLSIGNALNAME);
        r.readI64(&row.SITEID);
        r.readI64(&row.BAYID);
        r.readI64(&row.EQUIPID);
        r.readI64(&row.NEEDWFCHECK);
        r.readI64(&row.CLOSERULEID);
        r.readI64(&row.TRIPRULEID);
        if (!r.ok()) {
            return false;
        }
        wf.controls.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 28, &count)) {
        return false;
    }
    wf.signModels.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::CFGSIGNMODEL row;
        r.readI64(&row.SIGNID);
        r.readString(&row.SIGNNAME);
        r.readI64(&row.BANOBJECT);
        r.readI64(&row.BANTYPE);
        if (!r.ok()) {
            return false;
        }
        wf.signModels.append(row);
    }

    if (!r.readCount(kMaxVectorItems, 36, &count)) {
        return false;
    }
    wf.activeSigns.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        arp::HISSIGNDATA row;
        r.readI64(&row.ID);
        r.readI64(&row.MODELID);
        r.readI64(&row.EQUIPID);
        r.readString(&row.CREATEPERSON);
        r.readI64(&row.SIGNONLINE);
        if (!r.ok()) {
            return false;
        }
        wf.activeSigns.append(row);
    }

    *out = wf;
    return true;
}

void writeIdNameMap(core::BinaryWriter& w, const QMap<qint64, QString>& map)
{
    w.writeU32(static_cast<quint32>(map.size()));
    for (QMap<qint64, QString>::const_iterator it = map.constBegin(); it != map.constEnd(); ++it) {
        w.writeI64(it.key());
        w.writeString(it.value());
    }
}

bool readIdNameMap(core::BinaryReader& r, QMap<qint64, QString>* out)
{
    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 12, &count)) {
        return false;
    }
    QMap<qint64, QString> m;
    for (quint32 i = 0; i < count; ++i) {
        qint64 key = 0;
        QString val;
        r.readI64(&key);
        r.readString(&val);
        if (!r.ok()) {
            return false;
        }
        m.insert(key, val);
    }
    *out = m;
    return true;
}

void writeCatalog(core::BinaryWriter& w, const FepCatalog& cat)
{
    writeIdNameMap(w, cat.sites);
    writeIdNameMap(w, cat.bays);
    writeIdNameMap(w, cat.valueUnits);

    w.writeU32(static_cast<quint32>(cat.units.size()));
    for (int i = 0; i < cat.units.size(); ++i) {
        const FepCatalogUnit& u = cat.units.at(i);
        w.writeI64(u.unitId);
        w.writeString(u.unitName);
        w.writeI64(u.siteId);
    }

    w.writeU32(static_cast<quint32>(cat.ports.size()));
    for (int i = 0; i < cat.ports.size(); ++i) {
        const FepCatalogPort& p = cat.ports.at(i);
        w.writeI64(p.portId);
        w.writeString(p.name);
        w.writeString(p.protocolName);
        w.writeString(p.usage);
        w.writeI64(p.node);
        w.writeString(p.nodeName);
        w.writeI64(p.board);
        w.writeString(p.boardName);
        w.writeI64(p.boardOrder);
        w.writeI64(p.order);
        w.writeBool(p.opened);
    }

    w.writeU32(static_cast<quint32>(cat.analogs.size()));
    for (int i = 0; i < cat.analogs.size(); ++i) {
        const FepCatalogAnalog& a = cat.analogs.at(i);
        w.writeI64(a.signalId);
        w.writeString(a.signalName);
        w.writeI64(a.siteId);
        w.writeI64(a.bayId);
        w.writeI64(a.unitId);
        w.writeI64(a.pointId);
        w.writeI64(a.valUnitId);
        w.writeDouble(a.alarmTop);
        w.writeDouble(a.alarmBottom);
        w.writeDouble(a.scale);
        w.writeDouble(a.scope);
    }

    w.writeU32(static_cast<quint32>(cat.digitals.size()));
    for (int i = 0; i < cat.digitals.size(); ++i) {
        const FepCatalogDigital& d = cat.digitals.at(i);
        w.writeI64(d.signalId);
        w.writeString(d.signalName);
        w.writeI64(d.siteId);
        w.writeI64(d.bayId);
        w.writeI64(d.unitId);
        w.writeI64(d.pointId);
    }

    w.writeU32(static_cast<quint32>(cat.powers.size()));
    for (int i = 0; i < cat.powers.size(); ++i) {
        const FepCatalogPower& p = cat.powers.at(i);
        w.writeI64(p.signalId);
        w.writeString(p.signalName);
        w.writeI64(p.siteId);
        w.writeI64(p.bayId);
        w.writeI64(p.unitId);
        w.writeI64(p.pointId);
    }

    w.writeU32(static_cast<quint32>(cat.controls.size()));
    for (int i = 0; i < cat.controls.size(); ++i) {
        const FepCatalogControl& c = cat.controls.at(i);
        w.writeI64(c.signalId);
        w.writeString(c.signalName);
        w.writeI64(c.siteId);
        w.writeI64(c.bayId);
        w.writeI64(c.unitId);
        w.writeI64(c.closePointId);
        w.writeI64(c.controlType);
    }
}

bool readCatalog(core::BinaryReader& r, FepCatalog* out)
{
    FepCatalog cat;
    if (!readIdNameMap(r, &cat.sites) || !readIdNameMap(r, &cat.bays)
        || !readIdNameMap(r, &cat.valueUnits)) {
        return false;
    }

    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 20, &count)) {
        return false;
    }
    cat.units.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogUnit item;
        r.readI64(&item.unitId);
        r.readString(&item.unitName);
        r.readI64(&item.siteId);
        if (!r.ok()) {
            return false;
        }
        cat.units.append(item);
    }

    if (!r.readCount(kMaxVectorItems, 61, &count)) {
        return false;
    }
    cat.ports.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogPort p;
        r.readI64(&p.portId);
        r.readString(&p.name);
        r.readString(&p.protocolName);
        r.readString(&p.usage);
        r.readI64(&p.node);
        r.readString(&p.nodeName);
        r.readI64(&p.board);
        r.readString(&p.boardName);
        r.readI64(&p.boardOrder);
        r.readI64(&p.order);
        r.readBool(&p.opened);
        if (!r.ok()) {
            return false;
        }
        cat.ports.append(p);
    }

    if (!r.readCount(kMaxVectorItems, 84, &count)) {
        return false;
    }
    cat.analogs.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogAnalog a;
        r.readI64(&a.signalId);
        r.readString(&a.signalName);
        r.readI64(&a.siteId);
        r.readI64(&a.bayId);
        r.readI64(&a.unitId);
        r.readI64(&a.pointId);
        r.readI64(&a.valUnitId);
        r.readDouble(&a.alarmTop);
        r.readDouble(&a.alarmBottom);
        r.readDouble(&a.scale);
        r.readDouble(&a.scope);
        if (!r.ok()) {
            return false;
        }
        cat.analogs.append(a);
    }

    if (!r.readCount(kMaxVectorItems, 44, &count)) {
        return false;
    }
    cat.digitals.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogDigital d;
        r.readI64(&d.signalId);
        r.readString(&d.signalName);
        r.readI64(&d.siteId);
        r.readI64(&d.bayId);
        r.readI64(&d.unitId);
        r.readI64(&d.pointId);
        if (!r.ok()) {
            return false;
        }
        cat.digitals.append(d);
    }

    if (!r.readCount(kMaxVectorItems, 44, &count)) {
        return false;
    }
    cat.powers.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogPower p;
        r.readI64(&p.signalId);
        r.readString(&p.signalName);
        r.readI64(&p.siteId);
        r.readI64(&p.bayId);
        r.readI64(&p.unitId);
        r.readI64(&p.pointId);
        if (!r.ok()) {
            return false;
        }
        cat.powers.append(p);
    }

    if (!r.readCount(kMaxVectorItems, 52, &count)) {
        return false;
    }
    cat.controls.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepCatalogControl c;
        r.readI64(&c.signalId);
        r.readString(&c.signalName);
        r.readI64(&c.siteId);
        r.readI64(&c.bayId);
        r.readI64(&c.unitId);
        r.readI64(&c.closePointId);
        r.readI64(&c.controlType);
        if (!r.ok()) {
            return false;
        }
        cat.controls.append(c);
    }

    *out = cat;
    return true;
}

// 规范二进制载荷编码（大端固定前缀，无任何文本键名）：
//   [0..3]   uint32 内部魔数 "ARPB" (0x41525042)
//   [4..5]   uint16 结构版本 (2)
//   [6..7]   uint16 分节标志 (bit0 = hasWfTables)
//   [8..63]  14 x int32 实时库容量块（arp_mod_rtdbmng 与本模块按完全相同顺序读取）
//   [64..79] int64 nodeAliaId + int64 dbConfigVersion
//   随后依次写入 meta 字符串、nodes、ports、forwards、可选 wfTables 与 catalog。
QByteArray serializeCanonicalBinary(const FepBundle& bundle)
{
    core::BinaryWriter w(4096);
    w.writeU32(kInnerBinaryMagic);
    w.writeU16(kInnerSchemaVersion);
    w.writeU16(bundle.hasWfTables ? kSectionFlagWfTables : static_cast<quint16>(0u));

    w.writeI32(bundle.capacity.analogPoints);
    w.writeI32(bundle.capacity.digitalPoints);
    w.writeI32(bundle.capacity.powerPoints);
    w.writeI32(bundle.capacity.ycQueue);
    w.writeI32(bundle.capacity.yxQueue);
    w.writeI32(bundle.capacity.soeQueue);
    w.writeI32(bundle.capacity.commandQueue);
    w.writeI32(bundle.capacity.controlResultQueue);
    w.writeI32(bundle.capacity.controlDownQueue);
    w.writeI32(bundle.capacity.ackQueue);
    w.writeI32(bundle.capacity.ymQueue);
    w.writeI32(bundle.capacity.manualQueue);
    w.writeI32(bundle.capacity.autoSetpointSlots);
    w.writeI32(bundle.capacity.virtualDownQueue);

    w.writeI64(bundle.meta.nodeAliaId);
    w.writeI64(bundle.meta.dbConfigVersion);
    w.writeString(bundle.meta.bundleId);
    w.writeString(bundle.meta.nodeName);
    w.writeString(bundle.meta.publishedAtUtc);
    w.writeString(bundle.meta.publisher);
    w.writeString(bundle.meta.note);

    w.writeU32(static_cast<quint32>(bundle.nodes.size()));
    for (int i = 0; i < bundle.nodes.size(); ++i) {
        const FepNodeEndpoint& n = bundle.nodes.at(i);
        w.writeI64(n.nodeId);
        w.writeI64(n.nodeAliaId);
        w.writeString(n.nodeName);
        w.writeString(n.nodeAliaName);
        w.writeI64(n.nodeType);
        w.writeI64(n.hostSlaveProp);
        w.writeString(n.addressA);
        w.writeString(n.addressB);
        w.writeI32(n.bDoubleNet);
        w.writeI64(n.abFlag);
    }

    w.writeU32(static_cast<quint32>(bundle.ports.size()));
    for (int i = 0; i < bundle.ports.size(); ++i) {
        writePortConfig(w, bundle.ports.at(i));
    }

    w.writeU32(static_cast<quint32>(bundle.forwards.size()));
    for (int i = 0; i < bundle.forwards.size(); ++i) {
        writePortConfig(w, bundle.forwards.at(i));
    }

    if (bundle.hasWfTables) {
        writeWfTables(w, bundle.wfTables);
    }

    writeCatalog(w, bundle.catalog);
    return w.takeBytes();
}

bool deserializeCanonicalBinary(const QByteArray& binary, FepBundle* out, QString* error)
{
    core::BinaryReader r(binary);
    quint32 innerMagic = 0;
    quint16 schemaVer = 0;
    quint16 sectionFlags = 0;
    r.readU32(&innerMagic);
    r.readU16(&schemaVer);
    r.readU16(&sectionFlags);
    if (!r.ok() || innerMagic != kInnerBinaryMagic) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包内部二进制魔数无效");
        }
        return false;
    }
    if (schemaVer != kInnerSchemaVersion) {
        if (error != nullptr) {
            *error = QStringLiteral("不支持的前置配置包二进制结构版本：%1").arg(schemaVer);
        }
        return false;
    }
    if ((sectionFlags & static_cast<quint16>(~kSectionFlagWfTables)) != 0u) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包二进制分节标志非法");
        }
        return false;
    }

    FepBundle bundle;
    bundle.meta.formatVersion = static_cast<int>(schemaVer);
    bundle.hasWfTables = (sectionFlags & kSectionFlagWfTables) != 0u;

    r.readI32(&bundle.capacity.analogPoints);
    r.readI32(&bundle.capacity.digitalPoints);
    r.readI32(&bundle.capacity.powerPoints);
    r.readI32(&bundle.capacity.ycQueue);
    r.readI32(&bundle.capacity.yxQueue);
    r.readI32(&bundle.capacity.soeQueue);
    r.readI32(&bundle.capacity.commandQueue);
    r.readI32(&bundle.capacity.controlResultQueue);
    r.readI32(&bundle.capacity.controlDownQueue);
    r.readI32(&bundle.capacity.ackQueue);
    r.readI32(&bundle.capacity.ymQueue);
    r.readI32(&bundle.capacity.manualQueue);
    r.readI32(&bundle.capacity.autoSetpointSlots);
    r.readI32(&bundle.capacity.virtualDownQueue);

    r.readI64(&bundle.meta.nodeAliaId);
    r.readI64(&bundle.meta.dbConfigVersion);
    r.readString(&bundle.meta.bundleId);
    r.readString(&bundle.meta.nodeName);
    r.readString(&bundle.meta.publishedAtUtc);
    r.readString(&bundle.meta.publisher);
    r.readString(&bundle.meta.note);
    if (!r.ok()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包元信息段解码失败");
        }
        return false;
    }

    quint32 count = 0;
    if (!r.readCount(kMaxVectorItems, 60, &count)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包节点表解码失败");
        }
        return false;
    }
    bundle.nodes.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        FepNodeEndpoint ep;
        r.readI64(&ep.nodeId);
        r.readI64(&ep.nodeAliaId);
        r.readString(&ep.nodeName);
        r.readString(&ep.nodeAliaName);
        r.readI64(&ep.nodeType);
        r.readI64(&ep.hostSlaveProp);
        r.readString(&ep.addressA);
        r.readString(&ep.addressB);
        r.readI32(&ep.bDoubleNet);
        r.readI64(&ep.abFlag);
        if (!r.ok()) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包节点项解码失败");
            }
            return false;
        }
        bundle.nodes.append(ep);
    }

    if (!r.readCount(kMaxVectorItems, 64, &count)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包采集端口段解码失败");
        }
        return false;
    }
    bundle.ports.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        PortConfig cfg;
        if (!readPortConfig(r, &cfg)) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包采集端口配置解码失败");
            }
            return false;
        }
        bundle.ports.append(cfg);
    }

    if (!r.readCount(kMaxVectorItems, 64, &count)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包调度转发段解码失败");
        }
        return false;
    }
    bundle.forwards.reserve(static_cast<int>(count));
    for (quint32 i = 0; i < count; ++i) {
        PortConfig cfg;
        if (!readPortConfig(r, &cfg)) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包调度转发配置解码失败");
            }
            return false;
        }
        bundle.forwards.append(cfg);
    }

    if (bundle.hasWfTables && !readWfTables(r, &bundle.wfTables)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包五防规则段解码失败");
        }
        return false;
    }

    if (!readCatalog(r, &bundle.catalog)) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包实时点表目录段解码失败");
        }
        return false;
    }

    if (!r.atEnd()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包二进制载荷末尾存在未解析残余字节");
        }
        return false;
    }

    *out = bundle;
    return true;
}

QString portKindLabel(int portType)
{
    if (config::isSerialPortType(portType)) {
        return QStringLiteral("COM");
    }
    if (config::isNetworkPortType(portType)) {
        return QStringLiteral("ETH");
    }
    return config::isCanPortType(portType) ? QStringLiteral("CAN") : QStringLiteral("端口");
}

bool readNodesFromDb(arp::db::Database& db, QVector<FepNodeEndpoint>* out, QString* error)
{
    out->clear();
    QList<DbRow> rows;
    if (!db.queryRows(
            QStringLiteral("SELECT \"NODEID\", \"NODEALIAID\", \"NODENAME\", \"NODEALIANAME\", "
                           "\"NODETYPE\", \"HOSTSLAVEPROP\", \"NODEIP1\", \"NODEIP2\", "
                           "\"BDOUBLENET\", \"ABFLAG\" FROM \"RTNODEINFO\" ORDER BY \"NODEID\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow& row = rows.at(i);
        if (row.size() < 10) {
            continue;
        }
        FepNodeEndpoint ep;
        ep.nodeId = row.at(0).isNull() ? 0 : row.at(0).toInteger(0);
        ep.nodeAliaId = row.at(1).isNull() ? 0 : row.at(1).toInteger(0);
        ep.nodeName = row.at(2).isNull() ? QString() : row.at(2).text().trimmed();
        ep.nodeAliaName = row.at(3).isNull() ? QString() : row.at(3).text().trimmed();
        ep.nodeType = row.at(4).isNull() ? 0 : row.at(4).toInteger(0);
        ep.hostSlaveProp = row.at(5).isNull() ? 0 : row.at(5).toInteger(0);
        ep.addressA = row.at(6).isNull() ? QString() : row.at(6).text().trimmed();
        ep.addressB = row.at(7).isNull() ? QString() : row.at(7).text().trimmed();
        ep.bDoubleNet = row.at(8).isNull() ? 0 : static_cast<int>(row.at(8).toInteger(0));
        ep.abFlag = row.at(9).isNull() ? -1 : row.at(9).toInteger(-1);
        out->append(ep);
    }
    return true;
}

QString nodeCaptionFor(const QVector<FepNodeEndpoint>& nodes, qint64 aliaId)
{
    QStringList names;
    QStringList aliasNames;
    for (int i = 0; i < nodes.size(); ++i) {
        if (nodes.at(i).nodeAliaId != aliaId) {
            continue;
        }
        if (!nodes.at(i).nodeName.isEmpty()) {
            names.append(nodes.at(i).nodeName);
        }
        if (!nodes.at(i).nodeAliaName.isEmpty()
            && !aliasNames.contains(nodes.at(i).nodeAliaName)) {
            aliasNames.append(nodes.at(i).nodeAliaName);
        }
    }
    if (aliasNames.size() == 1) {
        return aliasNames.first();
    }
    if (!names.isEmpty()) {
        return names.join(QStringLiteral(" / "));
    }
    return aliaId > 0 ? QStringLiteral("逻辑节点 %1").arg(static_cast<qlonglong>(aliaId))
                      : QStringLiteral("整站前置");
}

bool writeFileAtomic(const QString& path, const QByteArray& bytes, QString* error)
{
    const QFileInfo fi(path);
    QDir dir(fi.absolutePath());
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        if (error != nullptr) {
            *error = QStringLiteral("无法创建目录：%1").arg(fi.absolutePath());
        }
        return false;
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法写入文件 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    if (file.write(bytes) != bytes.size() || !file.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("原子提交文件 %1 失败：%2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

}  // namespace

FepBundle::FepBundle()
    : meta()
    , capacity(rtdb::defaultPointLimits())
    , nodes()
    , ports()
    , forwards()
    , hasWfTables(false)
    , wfTables()
    , catalog()
{
    rtdb::setQueueDepths(&capacity);
}

QByteArray FepBundle::envSecret()
{
    const QByteArray key = qgetenv("ARP_FEP_KEY");
    if (!key.isEmpty()) {
        return key;
    }
    return qgetenv("ARP_NETBUS_SECRET");
}

bool FepBundle::envRequireSiteKey()
{
    const QString flag = QString::fromUtf8(qgetenv("ARP_FEP_REQUIRE_KEY")).trimmed().toLower();
    return flag == QLatin1String("1") || flag == QLatin1String("true")
           || flag == QLatin1String("yes") || flag == QLatin1String("on");
}

bool FepBundle::encodeWithSecret(const QByteArray& secret, bool requireSiteKey,
                                 QByteArray* outBytes, QString* sha256Hex, QString* error) const
{
    if (outBytes == nullptr) {
        return false;
    }
    const QByteArray canonical = serializeCanonicalBinary(*this);
    const QByteArray digest = QCryptographicHash::hash(canonical, QCryptographicHash::Sha256);
    if (!core::sealBlob(bundleMagic(), canonical, secret, requireSiteKey, outBytes, error)) {
        return false;
    }
    if (sha256Hex != nullptr) {
        *sha256Hex = QString::fromLatin1(digest.toHex());
    }
    return true;
}

QByteArray FepBundle::encode(QString* sha256Hex) const
{
    QByteArray out;
    if (!encodeWithSecret(envSecret(), envRequireSiteKey(), &out, sha256Hex, nullptr)) {
        return QByteArray();
    }
    return out;
}

bool FepBundle::decodeWithSecret(const QByteArray& rawBytes, const QByteArray& secret,
                                 bool requireSiteKey, FepBundle* out, QString* error)
{
    if (out == nullptr) {
        return false;
    }
    if (rawBytes.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包为空");
        }
        return false;
    }

    QByteArray canonical;
    core::SealInfo sealInfo;
    if (!core::unsealBlob(bundleMagic(), rawBytes, secret, requireSiteKey, &canonical, &sealInfo,
                          error)) {
        return false;
    }

    FepBundle bundle;
    if (!deserializeCanonicalBinary(canonical, &bundle, error)) {
        return false;
    }
    const QByteArray digest = QCryptographicHash::hash(canonical, QCryptographicHash::Sha256);
    bundle.meta.sha256 = QString::fromLatin1(digest.toHex());
    bundle.meta.siteKeyProtected = sealInfo.siteKeyProtected;
    *out = bundle;
    return true;
}

bool FepBundle::decode(const QByteArray& rawBytes, FepBundle* out, QString* error)
{
    return decodeWithSecret(rawBytes, envSecret(), envRequireSiteKey(), out, error);
}

bool FepBundle::saveToFile(const QString& path, QString* error) const
{
    QByteArray raw;
    if (!encodeWithSecret(envSecret(), envRequireSiteKey(), &raw, nullptr, error)) {
        return false;
    }
    return writeFileAtomic(path, raw, error);
}

bool FepBundle::loadFromFile(const QString& path, FepBundle* out, QString* error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法打开前置配置包 %1：%2").arg(path, file.errorString());
        }
        return false;
    }
    return decode(file.readAll(), out, error);
}

bool FepBundle::listNodesFromDatabase(const QString& dbIniPath, QVector<FepNodeEndpoint>* out,
                                      QString* error)
{
    if (out == nullptr) {
        return false;
    }
    arp::db::Database db;
    if (!db.loadFromIni(dbIniPath, error) || !db.open(error)) {
        return false;
    }
    return readNodesFromDb(db, out, error);
}

bool FepBundle::exportFromDatabase(const QString& dbIniPath, qint64 nodeAliaId,
                                   const QString& publisher, const QString& note, FepBundle* out,
                                   QString* error)
{
    if (out == nullptr) {
        return false;
    }
    arp::db::Database db;
    if (!db.loadFromIni(dbIniPath, error) || !db.open(error)) {
        return false;
    }
    config::ConfigSnapshot snapshot;
    if (!config::ConfigLoader().load(db, &snapshot, error)) {
        return false;
    }
    FepBundle bundle;
    if (!ConfigPortSource::buildChannelsFromSnapshot(db, snapshot, nodeAliaId, &bundle.ports,
                                                     &bundle.forwards, error)) {
        return false;
    }
    if (!readNodesFromDb(db, &bundle.nodes, error)) {
        return false;
    }
    qint64 dbVer = 0;
    QString ignored;
    if (operate::readConfigVersion(&db, &dbVer, &ignored)) {
        bundle.meta.dbConfigVersion = dbVer;
    }
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    bundle.meta.formatVersion = static_cast<int>(kInnerSchemaVersion);
    bundle.meta.nodeAliaId = nodeAliaId;
    bundle.meta.nodeName = nodeCaptionFor(bundle.nodes, nodeAliaId);
    bundle.meta.publishedAtUtc = nowUtc.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzzZ"));
    bundle.meta.publisher = publisher;
    bundle.meta.note = note;
    bundle.meta.bundleId =
        QStringLiteral("fep%1_v%2_%3")
            .arg(static_cast<qlonglong>(nodeAliaId))
            .arg(static_cast<qlonglong>(bundle.meta.dbConfigVersion))
            .arg(nowUtc.toString(QStringLiteral("yyyyMMddHHmmss")));

    // 收集本前置管辖的点号、端口与装置，用于定容与裁剪无库界面目录。
    QSet<qint64> analogSet;
    QSet<qint64> digitalSet;
    QSet<qint64> powerSet;
    QSet<qint64> controlSet;
    QSet<qint64> setpointSet;
    QSet<qint64> portIdSet;
    QSet<qint64> unitIdSet;

    auto collectChannel = [&](const PortConfig& cfg) {
        portIdSet.insert(cfg.port.PORTID);
        for (int p = 0; p < cfg.points.size(); ++p) {
            const PointBinding& pb = cfg.points.at(p);
            if (pb.unitId > 0) {
                unitIdSet.insert(pb.unitId);
            }
            if (pb.role == protocol::RoleAnalog) {
                analogSet.insert(pb.signalId);
            } else if (pb.role == protocol::RoleDigital) {
                digitalSet.insert(pb.signalId);
            } else if (pb.role == protocol::RolePower) {
                powerSet.insert(pb.signalId);
            }
        }
        for (int c = 0; c < cfg.controls.size(); ++c) {
            const ControlBinding& cb = cfg.controls.at(c);
            if (cb.unitId > 0) {
                unitIdSet.insert(cb.unitId);
            }
            if (cb.targetKind == rtdb::SetpointTargetArpSet) {
                setpointSet.insert(cb.ctrlSignalId);
            } else {
                controlSet.insert(cb.ctrlSignalId);
            }
        }
        if (cfg.iec61850.unitId > 0) {
            unitIdSet.insert(cfg.iec61850.unitId);
        }
        auto collectBindingStatusYx = [&digitalSet](const protocol::DualNetBinding& binding) {
            const qint64 statusIds[6] = {binding.aYxId, binding.bYxId,
                                         binding.aChannelUsingYxId, binding.bChannelUsingYxId,
                                         binding.card1YxId, binding.card2YxId};
            for (int s = 0; s < 6; ++s) {
                if (statusIds[s] > 0) {
                    digitalSet.insert(statusIds[s]);
                }
            }
        };
        collectBindingStatusYx(cfg.binding);
        for (int b = 0; b < cfg.extraBindings.size(); ++b) {
            collectBindingStatusYx(cfg.extraBindings.at(b));
        }
    };
    for (int i = 0; i < bundle.ports.size(); ++i) {
        collectChannel(bundle.ports.at(i));
    }
    for (int i = 0; i < bundle.forwards.size(); ++i) {
        collectChannel(bundle.forwards.at(i));
    }

    rtdb::PointCounts counts;
    counts.analog = analogSet.size();
    counts.digital = digitalSet.size();
    counts.power = powerSet.size();
    counts.autoSetpoints = controlSet.size() + setpointSet.size();
    bundle.capacity = rtdb::pointLimitsFor(counts);
    rtdb::setQueueDepths(&bundle.capacity);

    // 填充无库界面目录（名称表、端口树、四遥点表）。
    for (int i = 0; i < snapshot.sites.size(); ++i) {
        bundle.catalog.sites.insert(snapshot.sites.at(i).row.SITEID,
                                    snapshot.sites.at(i).row.SITENAME);
    }
    for (int i = 0; i < snapshot.bays.size(); ++i) {
        bundle.catalog.bays.insert(snapshot.bays.at(i).row.BAYID,
                                   snapshot.bays.at(i).row.BAYNAME);
    }
    {
        QList<DbRow> urows;
        if (db.queryRows(QStringLiteral("SELECT \"VALUNITID\", \"VALUNITNAME\" FROM \"STDVALUNIT\""),
                         QList<DbParam>(), &urows, &ignored)) {
            for (int i = 0; i < urows.size(); ++i) {
                if (urows.at(i).size() >= 2 && !urows.at(i).at(0).isNull()) {
                    bundle.catalog.valueUnits.insert(urows.at(i).at(0).toInteger(0),
                                                     urows.at(i).at(1).text().trimmed());
                }
            }
        }
    }
    QHash<qint64, QString> protoNames;
    {
        QList<DbRow> prows;
        if (db.queryRows(QStringLiteral("SELECT \"PROTOCOLID\", \"PROTOCOLNAME\" FROM \"PROTOCOLS\""),
                         QList<DbParam>(), &prows, &ignored)) {
            for (int i = 0; i < prows.size(); ++i) {
                if (prows.at(i).size() >= 2 && !prows.at(i).at(0).isNull()) {
                    protoNames.insert(prows.at(i).at(0).toInteger(0),
                                      prows.at(i).at(1).text().trimmed());
                }
            }
        }
    }
    QHash<qint64, acquire::CFGSECTION> sectionsById;
    for (int i = 0; i < snapshot.sections.size(); ++i) {
        sectionsById.insert(snapshot.sections.at(i).row.SECTID, snapshot.sections.at(i).row);
    }
    QHash<qint64, acquire::CFGCOMMPORT> commPortsById;
    for (int i = 0; i < snapshot.ports.size(); ++i) {
        commPortsById.insert(snapshot.ports.at(i).row.PORTID, snapshot.ports.at(i).row);
    }
    QHash<qint64, RTUNITINFO> unitsById;
    for (int i = 0; i < snapshot.units.size(); ++i) {
        const RTUNITINFO& u = snapshot.units.at(i).row;
        unitsById.insert(u.UNITID, u);
        if (unitIdSet.isEmpty() || unitIdSet.contains(u.UNITID)
            || (nodeAliaId > 0 && u.NODEALIAID == nodeAliaId)) {
            FepCatalogUnit cu;
            cu.unitId = u.UNITID;
            cu.unitName = u.UNITNAME;
            cu.siteId = u.SITEID;
            bundle.catalog.units.append(cu);
        }
    }
    auto addCatalogPort = [&](const PortConfig& cfg, bool isForward) {
        FepCatalogPort cp;
        cp.portId = cfg.port.PORTID;
        cp.protocolName =
            protoNames.value(cfg.port.PORTPROTOCOLID,
                             QStringLiteral("规约 %1")
                                 .arg(static_cast<qlonglong>(cfg.port.PORTPROTOCOLID)));
        cp.opened = cfg.port.IFOPENED != 0;
        cp.node = cfg.port.NODEALIAID;
        if (commPortsById.contains(cfg.port.PORTID)) {
            const acquire::CFGCOMMPORT& row = commPortsById.value(cfg.port.PORTID);
            const QString shortName =
                portKindLabel(static_cast<int>(row.PORTTYPE)) + QString::number(row.PORTINSECTID);
            const QString custom = row.PORTNAME.trimmed();
            cp.name = custom.isEmpty() ? shortName : shortName + QLatin1Char(' ') + custom;
            cp.usage = isForward ? QStringLiteral("监控") : QStringLiteral("采集");
            cp.order = row.PORTINSECTID;
            if (sectionsById.contains(row.SECTID)) {
                const acquire::CFGSECTION& sec = sectionsById.value(row.SECTID);
                cp.board = sec.SECTID;
                cp.boardName = sec.SECTNAME;
                cp.boardOrder = sec.SEQINNODE;
                if (sec.NODEALIAID > 0) {
                    cp.node = sec.NODEALIAID;
                }
            }
        } else if (cfg.kind == PortKind::Iec61850 && cfg.iec61850.unitId > 0) {
            const RTUNITINFO u = unitsById.value(cfg.iec61850.unitId);
            cp.name = u.UNITNAME.isEmpty()
                          ? QStringLiteral("装置 %1").arg(static_cast<qlonglong>(cfg.iec61850.unitId))
                          : u.UNITNAME;
            cp.usage = QStringLiteral("采集");
            cp.order = cfg.iec61850.unitId;
        } else {
            cp.name = cfg.channelName.isEmpty()
                          ? QStringLiteral("端口 %1").arg(static_cast<qlonglong>(cfg.port.PORTID))
                          : cfg.channelName;
            cp.usage = isForward ? QStringLiteral("监控") : QStringLiteral("采集");
        }
        cp.nodeName = nodeCaptionFor(bundle.nodes, cp.node);
        bundle.catalog.ports.append(cp);
    };
    for (int i = 0; i < bundle.ports.size(); ++i) {
        addCatalogPort(bundle.ports.at(i), false);
    }
    for (int i = 0; i < bundle.forwards.size(); ++i) {
        addCatalogPort(bundle.forwards.at(i), true);
    }

    const bool filterByOwned = (nodeAliaId > 0);
    for (int i = 0; i < snapshot.analogs.size(); ++i) {
        const RTANALOG& a = snapshot.analogs.at(i).row;
        if (filterByOwned && !analogSet.contains(a.YCSIGNALID)) {
            continue;
        }
        FepCatalogAnalog ca;
        ca.signalId = a.YCSIGNALID;
        ca.signalName = a.YCSIGNALNAME;
        ca.siteId = a.SITEID;
        ca.bayId = a.BAYID;
        ca.unitId = a.UNITID;
        ca.pointId = a.POINTID;
        ca.valUnitId = a.SIGUNITNAMEID;
        ca.alarmTop = a.ALARMTOP;
        ca.alarmBottom = a.ALARMBOTTOM;
        ca.scale = a.SCALE;
        ca.scope = a.SCOPE;
        bundle.catalog.analogs.append(ca);
    }
    for (int i = 0; i < snapshot.digitals.size(); ++i) {
        const RTDIGITAL& d = snapshot.digitals.at(i).row;
        if (filterByOwned && !digitalSet.contains(d.YXSIGNALID)) {
            continue;
        }
        FepCatalogDigital cd;
        cd.signalId = d.YXSIGNALID;
        cd.signalName = d.YXSIGNALNAME;
        cd.siteId = d.SITEID;
        cd.bayId = d.BAYID;
        cd.unitId = d.UNITID;
        cd.pointId = d.POINTID;
        bundle.catalog.digitals.append(cd);
    }
    for (int i = 0; i < snapshot.powers.size(); ++i) {
        const RTPOWER& p = snapshot.powers.at(i).row;
        if (filterByOwned && !powerSet.contains(p.YMSIGNALID)) {
            continue;
        }
        FepCatalogPower cp;
        cp.signalId = p.YMSIGNALID;
        cp.signalName = p.YMSIGNALNAME;
        cp.siteId = p.SITEID;
        cp.bayId = p.BAYID;
        cp.unitId = p.UNITID;
        cp.pointId = p.POINTID;
        bundle.catalog.powers.append(cp);
    }
    for (int i = 0; i < snapshot.controls.size(); ++i) {
        const RTCONTROL& c = snapshot.controls.at(i).row;
        if (filterByOwned && !controlSet.contains(c.CTRLSIGNALID)) {
            continue;
        }
        FepCatalogControl cc;
        cc.signalId = c.CTRLSIGNALID;
        cc.signalName = c.CTRLSIGNALNAME;
        cc.siteId = c.SITEID;
        cc.bayId = c.BAYID;
        cc.unitId = c.UNITID;
        cc.closePointId = c.CLOSEPOINTID;
        cc.controlType = c.CONTROLTYPE;
        bundle.catalog.controls.append(cc);
    }

    if (!bundle.forwards.isEmpty()) {
        QString wfErr;
        if (!wf::WfConfigLoader().load(db, &bundle.wfTables, &wfErr)) {
            if (error != nullptr) {
                *error = QStringLiteral("导出包含调度转发通道的 .arpfep 时加载五防表失败：%1")
                             .arg(wfErr.isEmpty() ? QStringLiteral("未知错误") : wfErr);
            }
            return false;
        }
        bundle.hasWfTables = true;
    }

    const QByteArray canonical = serializeCanonicalBinary(bundle);
    bundle.meta.sha256 = QString::fromLatin1(
        QCryptographicHash::hash(canonical, QCryptographicHash::Sha256).toHex());
    bundle.meta.siteKeyProtected = !envSecret().isEmpty();
    *out = bundle;
    return true;
}

std::vector<std::int64_t> FepBundle::ownedAnalogIds() const
{
    std::vector<std::int64_t> ids;
    for (int i = 0; i < ports.size(); ++i) {
        const QVector<PointBinding>& pts = ports.at(i).points;
        for (int p = 0; p < pts.size(); ++p) {
            if (pts.at(p).role == protocol::RoleAnalog && pts.at(p).signalId > 0) {
                ids.push_back(pts.at(p).signalId);
            }
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::vector<std::int64_t> FepBundle::ownedDigitalIds() const
{
    std::vector<std::int64_t> ids;
    for (int i = 0; i < ports.size(); ++i) {
        const PortConfig& cfg = ports.at(i);
        for (int p = 0; p < cfg.points.size(); ++p) {
            if (cfg.points.at(p).role == protocol::RoleDigital && cfg.points.at(p).signalId > 0) {
                ids.push_back(cfg.points.at(p).signalId);
            }
        }
        auto appendBindingStatusYx = [&ids](const protocol::DualNetBinding& binding) {
            const qint64 statusIds[6] = {binding.aYxId, binding.bYxId,
                                         binding.aChannelUsingYxId, binding.bChannelUsingYxId,
                                         binding.card1YxId, binding.card2YxId};
            for (int s = 0; s < 6; ++s) {
                if (statusIds[s] > 0) {
                    ids.push_back(statusIds[s]);
                }
            }
        };
        appendBindingStatusYx(cfg.binding);
        for (int b = 0; b < cfg.extraBindings.size(); ++b) {
            appendBindingStatusYx(cfg.extraBindings.at(b));
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::vector<std::int64_t> FepBundle::ownedPowerIds() const
{
    std::vector<std::int64_t> ids;
    for (int i = 0; i < ports.size(); ++i) {
        const QVector<PointBinding>& pts = ports.at(i).points;
        for (int p = 0; p < pts.size(); ++p) {
            if (pts.at(p).role == protocol::RolePower && pts.at(p).signalId > 0) {
                ids.push_back(pts.at(p).signalId);
            }
        }
    }
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    return ids;
}

std::vector<rtdb::ControlTargetKey> FepBundle::ownedControlTargets() const
{
    std::vector<rtdb::ControlTargetKey> keys;
    for (int i = 0; i < ports.size(); ++i) {
        const QVector<ControlBinding>& ctrls = ports.at(i).controls;
        for (int c = 0; c < ctrls.size(); ++c) {
            if (ctrls.at(c).virtualDevice || ctrls.at(c).ctrlSignalId <= 0) {
                continue;
            }
            rtdb::ControlTargetKey k;
            k.targetKind = ctrls.at(c).targetKind;
            k.targetId = ctrls.at(c).ctrlSignalId;
            keys.push_back(k);
        }
    }
    std::sort(keys.begin(), keys.end(),
              [](const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b) {
                  if (a.targetKind != b.targetKind) {
                      return a.targetKind < b.targetKind;
                  }
                  return a.targetId < b.targetId;
              });
    keys.erase(std::unique(keys.begin(), keys.end(),
                           [](const rtdb::ControlTargetKey& a, const rtdb::ControlTargetKey& b) {
                               return a.targetKind == b.targetKind && a.targetId == b.targetId;
                           }),
               keys.end());
    return keys;
}

FepBundleStore::FepBundleStore(const QString& directory)
    : m_directory(directory.trimmed())
{
}

QString FepBundleStore::directory() const
{
    return m_directory;
}

QString FepBundleStore::activePath() const
{
    return QDir(m_directory).filePath(QStringLiteral("active.arpfep"));
}

QString FepBundleStore::previousPath() const
{
    return QDir(m_directory).filePath(QStringLiteral("previous.arpfep"));
}

bool FepBundleStore::hasActive() const
{
    return QFile::exists(activePath());
}

bool FepBundleStore::hasPrevious() const
{
    return QFile::exists(previousPath());
}

bool FepBundleStore::loadActive(FepBundle* out, QString* error) const
{
    return FepBundle::loadFromFile(activePath(), out, error);
}

bool FepBundleStore::applyBytes(const QByteArray& rawBytes, FepBundle* appliedOut, QString* error)
{
    FepBundle decoded;
    if (!FepBundle::decode(rawBytes, &decoded, error)) {
        return false;
    }
    const QString act = activePath();
    if (QFile::exists(act)) {
        QFile prevSrc(act);
        if (prevSrc.open(QIODevice::ReadOnly)) {
            const QByteArray oldBytes = prevSrc.readAll();
            prevSrc.close();
            if (!oldBytes.isEmpty()) {
                QString backupErr;
                if (!writeFileAtomic(previousPath(), oldBytes, &backupErr)) {
                    if (error != nullptr) {
                        *error = QStringLiteral("备份旧配置包失败：%1").arg(backupErr);
                    }
                    return false;
                }
            }
        }
    }
    if (!writeFileAtomic(act, rawBytes, error)) {
        return false;
    }
    if (appliedOut != nullptr) {
        *appliedOut = decoded;
    }
    return true;
}

bool FepBundleStore::rollback(FepBundle* restoredOut, QString* error)
{
    const QString prev = previousPath();
    if (!QFile::exists(prev)) {
        if (error != nullptr) {
            *error = QStringLiteral("没有可回滚的上一版本配置包（%1 不存在）").arg(prev);
        }
        return false;
    }
    QFile prevFile(prev);
    if (!prevFile.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法读取上一版本配置包：%1").arg(prevFile.errorString());
        }
        return false;
    }
    const QByteArray prevBytes = prevFile.readAll();
    prevFile.close();
    return applyBytes(prevBytes, restoredOut, error);
}

}  // namespace front
}  // namespace arp
