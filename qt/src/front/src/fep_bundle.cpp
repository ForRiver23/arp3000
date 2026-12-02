#include "arp/front/fep_bundle.h"

#include "arp/config/comm_mount.h"
#include "arp/config/config_loader.h"
#include "arp/config/config_snapshot.h"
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
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>

#include <algorithm>
#include <cstring>

namespace arp {
namespace front {

namespace {

const char kBundleMagic[8] = {'A', 'R', 'P', 'F', 'E', 'P', '1', '\0'};
const int kBundleHeaderBytes = 8 + 32;

QString sKey(const char* ascii)
{
    return QString::fromLatin1(ascii);
}

QJsonValue i64Val(qint64 v)
{
    return QJsonValue(QString::number(v));
}

qint64 readI64(const QJsonObject& obj, const char* key, qint64 fallback = 0)
{
    const QJsonValue v = obj.value(sKey(key));
    if (v.isString()) {
        bool ok = false;
        const qint64 parsed = v.toString().toLongLong(&ok);
        return ok ? parsed : fallback;
    }
    if (v.isDouble()) {
        return static_cast<qint64>(v.toDouble());
    }
    return fallback;
}

int readInt(const QJsonObject& obj, const char* key, int fallback = 0)
{
    return static_cast<int>(readI64(obj, key, fallback));
}

double readDouble(const QJsonObject& obj, const char* key, double fallback = 0.0)
{
    const QJsonValue v = obj.value(sKey(key));
    return v.isDouble() ? v.toDouble() : fallback;
}

bool readBool(const QJsonObject& obj, const char* key, bool fallback = false)
{
    const QJsonValue v = obj.value(sKey(key));
    return v.isBool() ? v.toBool() : fallback;
}

QString readStr(const QJsonObject& obj, const char* key, const QString& fallback = QString())
{
    const QJsonValue v = obj.value(sKey(key));
    return v.isString() ? v.toString() : fallback;
}

QJsonArray encodeStringList(const QStringList& list)
{
    QJsonArray arr;
    for (int i = 0; i < list.size(); ++i) {
        arr.append(list.at(i));
    }
    return arr;
}

QStringList decodeStringList(const QJsonArray& arr)
{
    QStringList out;
    for (int i = 0; i < arr.size(); ++i) {
        out.append(arr.at(i).toString());
    }
    return out;
}

QJsonObject encodeDualNet(const protocol::DualNetBinding& b)
{
    QJsonObject o;
    o.insert(sKey("doubleNet"), b.doubleNet);
    o.insert(sKey("bDoubleNet"), b.bDoubleNet);
    o.insert(sKey("doubleMainOrMainSlave"), b.doubleMainOrMainSlave);
    o.insert(sKey("protocolsId"), i64Val(b.protocolsId));
    o.insert(sKey("card1YxId"), i64Val(b.card1YxId));
    o.insert(sKey("card2YxId"), i64Val(b.card2YxId));
    o.insert(sKey("aYxId"), i64Val(b.aYxId));
    o.insert(sKey("bYxId"), i64Val(b.bYxId));
    o.insert(sKey("aChannelUsingYxId"), i64Val(b.aChannelUsingYxId));
    o.insert(sKey("bChannelUsingYxId"), i64Val(b.bChannelUsingYxId));
    o.insert(sKey("portA"), b.portA);
    o.insert(sKey("portB"), b.portB);
    return o;
}

protocol::DualNetBinding decodeDualNet(const QJsonObject& o)
{
    protocol::DualNetBinding b;
    b.doubleNet = readInt(o, "doubleNet", 0);
    b.bDoubleNet = readInt(o, "bDoubleNet", 0);
    b.doubleMainOrMainSlave = readInt(o, "doubleMainOrMainSlave", 0);
    b.protocolsId = readI64(o, "protocolsId", 0);
    b.card1YxId = readI64(o, "card1YxId", 0);
    b.card2YxId = readI64(o, "card2YxId", 0);
    b.aYxId = readI64(o, "aYxId", 0);
    b.bYxId = readI64(o, "bYxId", 0);
    b.aChannelUsingYxId = readI64(o, "aChannelUsingYxId", 0);
    b.bChannelUsingYxId = readI64(o, "bChannelUsingYxId", 0);
    b.portA = readInt(o, "portA", 0);
    b.portB = readInt(o, "portB", 0);
    return b;
}

QJsonObject encodeCommPortLink(const protocol::CommPortLink& p)
{
    QJsonObject o;
    o.insert(sKey("PORTID"), i64Val(p.PORTID));
    o.insert(sKey("PORTLOGICID"), i64Val(p.PORTLOGICID));
    o.insert(sKey("IFOPENED"), p.IFOPENED);
    o.insert(sKey("PORTUSAGE"), p.PORTUSAGE);
    o.insert(sKey("NODEALIAID"), i64Val(p.NODEALIAID));
    o.insert(sKey("SITEID"), i64Val(p.SITEID));
    o.insert(sKey("PORTINSECTID"), p.PORTINSECTID);
    o.insert(sKey("SLAVEPORTINSECTID"), p.SLAVEPORTINSECTID);
    o.insert(sKey("MAINSLAVE"), p.MAINSLAVE);
    o.insert(sKey("PORTTYPE"), p.PORTTYPE);
    o.insert(sKey("PORTPROTOCOLID"), i64Val(p.PORTPROTOCOLID));
    o.insert(sKey("POLLINGINTV"), p.POLLINGINTV);
    o.insert(sKey("IDLEINTV"), p.IDLEINTV);
    o.insert(sKey("PARAASYNMODE"), p.serial.PARAASYNMODE);
    o.insert(sKey("PARAASYNBAUD"), p.serial.PARAASYNBAUD);
    o.insert(sKey("PARAASYNDATABIT"), p.serial.PARAASYNDATABIT);
    o.insert(sKey("PARAASYNSTOPBIT"), p.serial.PARAASYNSTOPBIT);
    o.insert(sKey("PARAASYNCHECKBIT"), p.serial.PARAASYNCHECKBIT);
    o.insert(sKey("PARANETPORT"), p.net.PARANETPORT);
    o.insert(sKey("useBackup"), p.net.useBackup);
    o.insert(sKey("PARANETADDR"), p.net.PARANETADDR);
    o.insert(sKey("PARANETADDRB"), p.net.PARANETADDRB);
    o.insert(sKey("PARACANMODE"), p.can.PARACANMODE);
    o.insert(sKey("PARACANSPEED"), p.can.PARACANSPEED);
    return o;
}

protocol::CommPortLink decodeCommPortLink(const QJsonObject& o)
{
    protocol::CommPortLink p;
    p.PORTID = readI64(o, "PORTID", 0);
    p.PORTLOGICID = readI64(o, "PORTLOGICID", 0);
    p.IFOPENED = readInt(o, "IFOPENED", 0);
    p.PORTUSAGE = readInt(o, "PORTUSAGE", 0);
    p.NODEALIAID = readI64(o, "NODEALIAID", 0);
    p.SITEID = readI64(o, "SITEID", 0);
    p.PORTINSECTID = readInt(o, "PORTINSECTID", 0);
    p.SLAVEPORTINSECTID = readInt(o, "SLAVEPORTINSECTID", 0);
    p.MAINSLAVE = readInt(o, "MAINSLAVE", 0);
    p.PORTTYPE = readInt(o, "PORTTYPE", 0);
    p.PORTPROTOCOLID = readI64(o, "PORTPROTOCOLID", 0);
    p.POLLINGINTV = readInt(o, "POLLINGINTV", 0);
    p.IDLEINTV = readInt(o, "IDLEINTV", 0);
    p.serial.PARAASYNMODE = readInt(o, "PARAASYNMODE", 0);
    p.serial.PARAASYNBAUD = readInt(o, "PARAASYNBAUD", 0);
    p.serial.PARAASYNDATABIT = readInt(o, "PARAASYNDATABIT", 0);
    p.serial.PARAASYNSTOPBIT = readInt(o, "PARAASYNSTOPBIT", 0);
    p.serial.PARAASYNCHECKBIT = readInt(o, "PARAASYNCHECKBIT", 0);
    p.net.PARANETPORT = readInt(o, "PARANETPORT", 0);
    p.net.useBackup = readBool(o, "useBackup", false);
    p.net.PARANETADDR = readStr(o, "PARANETADDR");
    p.net.PARANETADDRB = readStr(o, "PARANETADDRB");
    p.can.PARACANMODE = readInt(o, "PARACANMODE", 0);
    p.can.PARACANSPEED = readInt(o, "PARACANSPEED", 0);
    return p;
}

QJsonObject encodePointBinding(const PointBinding& pt)
{
    QJsonObject o;
    o.insert(sKey("role"), static_cast<int>(pt.role));
    o.insert(sKey("pointId"), pt.pointId);
    o.insert(sKey("signalId"), i64Val(pt.signalId));
    if (pt.unitId != 0) o.insert(sKey("unitId"), i64Val(pt.unitId));
    if (pt.unitPointNo != 0) o.insert(sKey("unitPointNo"), pt.unitPointNo);
    if (pt.deviceAddress >= 0) o.insert(sKey("deviceAddress"), pt.deviceAddress);
    if (pt.soeTransfer) o.insert(sKey("soeTransfer"), true);
    if (pt.analogForm != AnalogForm::ShortFloat) {
        o.insert(sKey("analogForm"), static_cast<int>(pt.analogForm));
    }
    if (pt.fullScale != 0.0) o.insert(sKey("fullScale"), pt.fullScale);
    if (pt.scaleFactor != 1.0) o.insert(sKey("scaleFactor"), pt.scaleFactor);
    if (pt.ycDeadband != 0.0) o.insert(sKey("ycDeadband"), pt.ycDeadband);
    if (pt.modbusFunction != 0) o.insert(sKey("modbusFunction"), pt.modbusFunction);
    if (pt.modbusDataType != ModbusDataType::Default) {
        o.insert(sKey("modbusDataType"), static_cast<int>(pt.modbusDataType));
    }
    if (pt.modbusWordSwap >= 0) o.insert(sKey("modbusWordSwap"), pt.modbusWordSwap);
    if (pt.modbusByteOrder >= 0) o.insert(sKey("modbusByteOrder"), pt.modbusByteOrder);
    if (pt.modbusSignParam != 0) o.insert(sKey("modbusSignParam"), i64Val(pt.modbusSignParam));
    if (pt.analogScale != 0.0) o.insert(sKey("analogScale"), pt.analogScale);
    if (pt.analogScope != 0.0) o.insert(sKey("analogScope"), pt.analogScope);
    if (pt.analogTimesPara != 0.0) o.insert(sKey("analogTimesPara"), pt.analogTimesPara);
    if (pt.analogAddPara != 0.0) o.insert(sKey("analogAddPara"), pt.analogAddPara);
    if (pt.analogPtOrCt != 0.0) o.insert(sKey("analogPtOrCt"), pt.analogPtOrCt);
    return o;
}

PointBinding decodePointBinding(const QJsonObject& o)
{
    PointBinding pt;
    pt.role = static_cast<protocol::PointRole>(readInt(o, "role", 0));
    pt.pointId = readInt(o, "pointId", 0);
    pt.signalId = readI64(o, "signalId", 0);
    pt.unitId = readI64(o, "unitId", 0);
    pt.unitPointNo = readInt(o, "unitPointNo", 0);
    pt.deviceAddress = readInt(o, "deviceAddress", -1);
    pt.soeTransfer = readBool(o, "soeTransfer", false);
    pt.analogForm = static_cast<AnalogForm>(readInt(o, "analogForm", 0));
    pt.fullScale = readDouble(o, "fullScale", 0.0);
    pt.scaleFactor = readDouble(o, "scaleFactor", 1.0);
    pt.ycDeadband = readDouble(o, "ycDeadband", 0.0);
    pt.modbusFunction = readInt(o, "modbusFunction", 0);
    pt.modbusDataType = static_cast<ModbusDataType>(readInt(o, "modbusDataType", 0));
    pt.modbusWordSwap = readInt(o, "modbusWordSwap", -1);
    pt.modbusByteOrder = readInt(o, "modbusByteOrder", -1);
    pt.modbusSignParam = static_cast<quint32>(readI64(o, "modbusSignParam", 0));
    pt.analogScale = readDouble(o, "analogScale", 0.0);
    pt.analogScope = readDouble(o, "analogScope", 0.0);
    pt.analogTimesPara = readDouble(o, "analogTimesPara", 0.0);
    pt.analogAddPara = readDouble(o, "analogAddPara", 0.0);
    pt.analogPtOrCt = readDouble(o, "analogPtOrCt", 0.0);
    return pt;
}

QJsonObject encodeControlBinding(const ControlBinding& cb)
{
    QJsonObject o;
    o.insert(sKey("ctrlSignalId"), i64Val(cb.ctrlSignalId));
    if (cb.targetKind != 0) o.insert(sKey("targetKind"), cb.targetKind);
    o.insert(sKey("pointId"), cb.pointId);
    if (cb.tripPointId >= 0) o.insert(sKey("tripPointId"), cb.tripPointId);
    if (cb.stopPointId >= 0) o.insert(sKey("stopPointId"), cb.stopPointId);
    if (cb.deviceAddress >= 0) o.insert(sKey("deviceAddress"), cb.deviceAddress);
    if (cb.unitId != 0) o.insert(sKey("unitId"), i64Val(cb.unitId));
    if (cb.unitPointNo != 0) o.insert(sKey("unitPointNo"), cb.unitPointNo);
    if (cb.controlType != 0) o.insert(sKey("controlType"), cb.controlType);
    if (cb.needCheckValue) o.insert(sKey("needCheckValue"), true);
    if (cb.virtualDevice) o.insert(sKey("virtualDevice"), true);
    if (cb.linkAnalogId != 0) o.insert(sKey("linkAnalogId"), i64Val(cb.linkAnalogId));
    if (cb.parallelControlNum != 1) o.insert(sKey("parallelControlNum"), cb.parallelControlNum);
    if (cb.parallelSetNum != 1) o.insert(sKey("parallelSetNum"), cb.parallelSetNum);
    if (cb.setpointType != 6) o.insert(sKey("setpointType"), cb.setpointType);
    if (cb.setpointSbo) o.insert(sKey("setpointSbo"), true);
    if (cb.dispatchFullScale != 0.0) o.insert(sKey("dispatchFullScale"), cb.dispatchFullScale);
    if (cb.dispatchScaleFactor != 0.0) o.insert(sKey("dispatchScaleFactor"), cb.dispatchScaleFactor);
    if (cb.analogScale != 0.0) o.insert(sKey("analogScale"), cb.analogScale);
    if (cb.analogScope != 0.0) o.insert(sKey("analogScope"), cb.analogScope);
    if (cb.analogTimesPara != 0.0) o.insert(sKey("analogTimesPara"), cb.analogTimesPara);
    if (cb.analogAddPara != 0.0) o.insert(sKey("analogAddPara"), cb.analogAddPara);
    if (cb.analogPtOrCt != 0.0) o.insert(sKey("analogPtOrCt"), cb.analogPtOrCt);
    if (cb.modbusKind != ModbusControlKind::Legacy) {
        o.insert(sKey("modbusKind"), static_cast<int>(cb.modbusKind));
        if (cb.modbusKind == ModbusControlKind::Yk) {
            QJsonObject r;
            r.insert(sKey("fc"), cb.ykRule.functionCode);
            r.insert(sKey("reg"), cb.ykRule.regAddr);
            r.insert(sKey("cnt"), cb.ykRule.count);
            r.insert(sKey("idx"), cb.ykRule.deviceIndex);
            r.insert(sKey("on"), cb.ykRule.onValue);
            r.insert(sKey("off"), cb.ykRule.offValue);
            r.insert(sKey("onOffs"), cb.ykRule.onAddrOffset);
            r.insert(sKey("offOffs"), cb.ykRule.offAddrOffset);
            r.insert(sKey("sel"), i64Val(cb.ykRule.selectMode));
            o.insert(sKey("ykRule"), r);
        } else if (cb.modbusKind == ModbusControlKind::Ykb) {
            QJsonObject r;
            r.insert(sKey("fc"), cb.ykbRule.functionCode);
            r.insert(sKey("reg"), cb.ykbRule.regAddr);
            r.insert(sKey("idx"), cb.ykbRule.deviceIndex);
            r.insert(sKey("bit"), cb.ykbRule.bitOffset);
            r.insert(sKey("w"), cb.ykbRule.bitWidth);
            r.insert(sKey("dir"), cb.ykbRule.directValueMode);
            r.insert(sKey("on"), cb.ykbRule.onValue);
            r.insert(sKey("off"), cb.ykbRule.offValue);
            r.insert(sKey("onOffs"), cb.ykbRule.onAddrOffset);
            r.insert(sKey("offOffs"), cb.ykbRule.offAddrOffset);
            r.insert(sKey("sel"), i64Val(cb.ykbRule.selectMode));
            o.insert(sKey("ykbRule"), r);
        } else if (cb.modbusKind == ModbusControlKind::Yt) {
            QJsonObject r;
            r.insert(sKey("fc"), cb.ytRule.functionCode);
            r.insert(sKey("reg"), cb.ytRule.regAddr);
            r.insert(sKey("cnt"), cb.ytRule.count);
            r.insert(sKey("idx"), cb.ytRule.deviceIndex);
            r.insert(sKey("dt"), static_cast<int>(cb.ytRule.dataType));
            r.insert(sKey("bo"), static_cast<int>(cb.ytRule.byteOrder));
            o.insert(sKey("ytRule"), r);
        } else if (cb.modbusKind == ModbusControlKind::Ytb) {
            QJsonObject r;
            r.insert(sKey("fc"), cb.ytbRule.functionCode);
            r.insert(sKey("reg"), cb.ytbRule.regAddr);
            r.insert(sKey("idx"), cb.ytbRule.deviceIndex);
            r.insert(sKey("bit"), cb.ytbRule.bitOffset);
            r.insert(sKey("w"), cb.ytbRule.bitWidth);
            r.insert(sKey("dt"), cb.ytbRule.dataType);
            r.insert(sKey("max"), i64Val(cb.ytbRule.maxValue));
            o.insert(sKey("ytbRule"), r);
        }
    }
    return o;
}

ControlBinding decodeControlBinding(const QJsonObject& o)
{
    ControlBinding cb;
    cb.ctrlSignalId = readI64(o, "ctrlSignalId", 0);
    cb.targetKind = readInt(o, "targetKind", 0);
    cb.pointId = readInt(o, "pointId", 0);
    cb.tripPointId = readInt(o, "tripPointId", -1);
    cb.stopPointId = readInt(o, "stopPointId", -1);
    cb.deviceAddress = readInt(o, "deviceAddress", -1);
    cb.unitId = readI64(o, "unitId", 0);
    cb.unitPointNo = readInt(o, "unitPointNo", 0);
    cb.controlType = readInt(o, "controlType", 0);
    cb.needCheckValue = readBool(o, "needCheckValue", false);
    cb.virtualDevice = readBool(o, "virtualDevice", false);
    cb.linkAnalogId = readI64(o, "linkAnalogId", 0);
    cb.parallelControlNum = readInt(o, "parallelControlNum", 1);
    cb.parallelSetNum = readInt(o, "parallelSetNum", 1);
    cb.setpointType = readInt(o, "setpointType", 6);
    cb.setpointSbo = readBool(o, "setpointSbo", false);
    cb.dispatchFullScale = readDouble(o, "dispatchFullScale", 0.0);
    cb.dispatchScaleFactor = readDouble(o, "dispatchScaleFactor", 0.0);
    cb.analogScale = readDouble(o, "analogScale", 0.0);
    cb.analogScope = readDouble(o, "analogScope", 0.0);
    cb.analogTimesPara = readDouble(o, "analogTimesPara", 0.0);
    cb.analogAddPara = readDouble(o, "analogAddPara", 0.0);
    cb.analogPtOrCt = readDouble(o, "analogPtOrCt", 0.0);
    cb.modbusKind = static_cast<ModbusControlKind>(readInt(o, "modbusKind", 0));
    if (cb.modbusKind == ModbusControlKind::Yk) {
        const QJsonObject r = o.value(sKey("ykRule")).toObject();
        cb.ykRule.functionCode = static_cast<quint8>(readInt(r, "fc", 5));
        cb.ykRule.regAddr = static_cast<quint16>(readInt(r, "reg", 0));
        cb.ykRule.count = static_cast<quint16>(readInt(r, "cnt", 1));
        cb.ykRule.deviceIndex = static_cast<quint16>(readInt(r, "idx", 1));
        cb.ykRule.onValue = static_cast<quint16>(readInt(r, "on", 0xFF00));
        cb.ykRule.offValue = static_cast<quint16>(readInt(r, "off", 0));
        cb.ykRule.onAddrOffset = static_cast<quint16>(readInt(r, "onOffs", 0));
        cb.ykRule.offAddrOffset = static_cast<quint16>(readInt(r, "offOffs", 0));
        cb.ykRule.selectMode = static_cast<quint32>(readI64(r, "sel", 0));
    } else if (cb.modbusKind == ModbusControlKind::Ykb) {
        const QJsonObject r = o.value(sKey("ykbRule")).toObject();
        cb.ykbRule.functionCode = static_cast<quint8>(readInt(r, "fc", 6));
        cb.ykbRule.regAddr = static_cast<quint16>(readInt(r, "reg", 0));
        cb.ykbRule.deviceIndex = static_cast<quint16>(readInt(r, "idx", 1));
        cb.ykbRule.bitOffset = static_cast<quint16>(readInt(r, "bit", 0));
        cb.ykbRule.bitWidth = static_cast<quint8>(readInt(r, "w", 1));
        cb.ykbRule.directValueMode = readBool(r, "dir", false);
        cb.ykbRule.onValue = static_cast<quint16>(readInt(r, "on", 1));
        cb.ykbRule.offValue = static_cast<quint16>(readInt(r, "off", 0));
        cb.ykbRule.onAddrOffset = static_cast<quint16>(readInt(r, "onOffs", 0));
        cb.ykbRule.offAddrOffset = static_cast<quint16>(readInt(r, "offOffs", 0));
        cb.ykbRule.selectMode = static_cast<quint32>(readI64(r, "sel", 0));
    } else if (cb.modbusKind == ModbusControlKind::Yt) {
        const QJsonObject r = o.value(sKey("ytRule")).toObject();
        cb.ytRule.functionCode = static_cast<quint8>(readInt(r, "fc", 6));
        cb.ytRule.regAddr = static_cast<quint16>(readInt(r, "reg", 0));
        cb.ytRule.count = static_cast<quint16>(readInt(r, "cnt", 1));
        cb.ytRule.deviceIndex = static_cast<quint16>(readInt(r, "idx", 1));
        cb.ytRule.dataType = static_cast<protocol::ModbusYtType>(readInt(r, "dt", 0));
        cb.ytRule.byteOrder = static_cast<protocol::ModbusByteOrder>(readInt(r, "bo", 0));
    } else if (cb.modbusKind == ModbusControlKind::Ytb) {
        const QJsonObject r = o.value(sKey("ytbRule")).toObject();
        cb.ytbRule.functionCode = static_cast<quint8>(readInt(r, "fc", 6));
        cb.ytbRule.regAddr = static_cast<quint16>(readInt(r, "reg", 0));
        cb.ytbRule.deviceIndex = static_cast<quint16>(readInt(r, "idx", 1));
        cb.ytbRule.bitOffset = static_cast<quint16>(readInt(r, "bit", 0));
        cb.ytbRule.bitWidth = static_cast<quint8>(readInt(r, "w", 1));
        cb.ytbRule.dataType = static_cast<quint8>(readInt(r, "dt", 0));
        cb.ytbRule.maxValue = static_cast<quint32>(readI64(r, "max", 1));
    }
    return cb;
}

QJsonObject encodeIec61850(const Iec61850UnitConfig& u)
{
    QJsonObject o;
    o.insert(sKey("unitId"), i64Val(u.unitId));
    o.insert(sKey("modelId"), i64Val(u.modelId));
    o.insert(sKey("iedName"), u.iedName);
    o.insert(sKey("serverName"), u.serverName);
    o.insert(sKey("aRcbNo"), u.aRcbNo);
    o.insert(sKey("bRcbNo"), u.bRcbNo);
    o.insert(sKey("keepaliveIntervalMs"), u.keepaliveIntervalMs);
    o.insert(sKey("requestTimeoutMs"), u.requestTimeoutMs);
    o.insert(sKey("rcbSilentTimeoutMs"), u.rcbSilentTimeoutMs);
    if (!u.entryIdDir.isEmpty()) o.insert(sKey("entryIdDir"), u.entryIdDir);
    QJsonArray rcbs;
    for (int i = 0; i < u.rcbs.size(); ++i) {
        QJsonObject r;
        r.insert(sKey("ld"), u.rcbs.at(i).ldName);
        r.insert(sKey("rcb"), u.rcbs.at(i).rcbName);
        r.insert(sKey("ds"), u.rcbs.at(i).dataSetName);
        r.insert(sKey("buf"), u.rcbs.at(i).buffered);
        r.insert(sKey("intgPdMs"), u.rcbs.at(i).intgPdMs);
        rcbs.append(r);
    }
    o.insert(sKey("rcbs"), rcbs);
    QJsonArray vars;
    for (int i = 0; i < u.vars.size(); ++i) {
        QJsonObject v;
        v.insert(sKey("id"), i64Val(u.vars.at(i).scadaLinkId));
        v.insert(sKey("app"), u.vars.at(i).appDataType);
        v.insert(sKey("mms"), u.vars.at(i).mmsDataType);
        v.insert(sKey("var"), u.vars.at(i).mmsVarName);
        v.insert(sKey("ds"), u.vars.at(i).dataSetName);
        v.insert(sKey("lvl"), u.vars.at(i).mmsLevel);
        vars.append(v);
    }
    o.insert(sKey("vars"), vars);
    QJsonArray soes;
    for (int i = 0; i < u.soes.size(); ++i) {
        QJsonObject s;
        s.insert(sKey("id"), i64Val(u.soes.at(i).scadaLinkId));
        s.insert(sKey("ds"), u.soes.at(i).dataSetName);
        s.insert(sKey("idx"), u.soes.at(i).stateIdx);
        s.insert(sKey("st"), u.soes.at(i).stValLevel);
        s.insert(sKey("q"), u.soes.at(i).qLevel);
        s.insert(sKey("t"), u.soes.at(i).tLevel);
        soes.append(s);
    }
    o.insert(sKey("soes"), soes);
    QJsonArray ctrls;
    for (int i = 0; i < u.controls.size(); ++i) {
        QJsonObject c;
        c.insert(sKey("id"), i64Val(u.controls.at(i).ctrlSignalId));
        c.insert(sKey("tk"), u.controls.at(i).targetKind);
        c.insert(sKey("var"), u.controls.at(i).mmsVarName);
        if (!u.controls.at(i).stopMmsVarName.isEmpty()) {
            c.insert(sKey("stopVar"), u.controls.at(i).stopMmsVarName);
        }
        c.insert(sKey("ct"), u.controls.at(i).controlType);
        ctrls.append(c);
    }
    o.insert(sKey("controls"), ctrls);
    return o;
}

Iec61850UnitConfig decodeIec61850(const QJsonObject& o)
{
    Iec61850UnitConfig u;
    u.unitId = readI64(o, "unitId", 0);
    u.modelId = readI64(o, "modelId", 0);
    u.iedName = readStr(o, "iedName");
    u.serverName = readStr(o, "serverName");
    u.aRcbNo = readInt(o, "aRcbNo", 1);
    u.bRcbNo = readInt(o, "bRcbNo", 2);
    u.keepaliveIntervalMs = readInt(o, "keepaliveIntervalMs", 20000);
    u.requestTimeoutMs = readInt(o, "requestTimeoutMs", 5000);
    u.rcbSilentTimeoutMs = readInt(o, "rcbSilentTimeoutMs", 120000);
    u.entryIdDir = readStr(o, "entryIdDir");
    const QJsonArray rcbs = o.value(sKey("rcbs")).toArray();
    for (int i = 0; i < rcbs.size(); ++i) {
        const QJsonObject r = rcbs.at(i).toObject();
        protocol::Iec61850RcbConfig cfg;
        cfg.ldName = readStr(r, "ld");
        cfg.rcbName = readStr(r, "rcb");
        cfg.dataSetName = readStr(r, "ds");
        cfg.buffered = readBool(r, "buf", true);
        cfg.intgPdMs = readInt(r, "intgPdMs", 180000);
        u.rcbs.append(cfg);
    }
    const QJsonArray vars = o.value(sKey("vars")).toArray();
    for (int i = 0; i < vars.size(); ++i) {
        const QJsonObject v = vars.at(i).toObject();
        Iec61850VarBinding vb;
        vb.scadaLinkId = readI64(v, "id", 0);
        vb.appDataType = readInt(v, "app", 0);
        vb.mmsDataType = readInt(v, "mms", 0);
        vb.mmsVarName = readStr(v, "var");
        vb.dataSetName = readStr(v, "ds");
        vb.mmsLevel = readStr(v, "lvl");
        u.vars.append(vb);
    }
    const QJsonArray soes = o.value(sKey("soes")).toArray();
    for (int i = 0; i < soes.size(); ++i) {
        const QJsonObject s = soes.at(i).toObject();
        Iec61850SoeBinding sb;
        sb.scadaLinkId = readI64(s, "id", 0);
        sb.dataSetName = readStr(s, "ds");
        sb.stateIdx = readInt(s, "idx", 0);
        sb.stValLevel = readStr(s, "st");
        sb.qLevel = readStr(s, "q");
        sb.tLevel = readStr(s, "t");
        u.soes.append(sb);
    }
    const QJsonArray ctrls = o.value(sKey("controls")).toArray();
    for (int i = 0; i < ctrls.size(); ++i) {
        const QJsonObject c = ctrls.at(i).toObject();
        Iec61850ControlBinding cb;
        cb.ctrlSignalId = readI64(c, "id", 0);
        cb.targetKind = readInt(c, "tk", 0);
        cb.mmsVarName = readStr(c, "var");
        cb.stopMmsVarName = readStr(c, "stopVar");
        cb.controlType = readInt(c, "ct", 0);
        u.controls.append(cb);
    }
    return u;
}

QJsonObject encodePortConfig(const PortConfig& cfg)
{
    QJsonObject o;
    o.insert(sKey("kind"), static_cast<int>(cfg.kind));
    o.insert(sKey("port"), encodeCommPortLink(cfg.port));
    o.insert(sKey("binding"), encodeDualNet(cfg.binding));
    if (!cfg.extraBindings.isEmpty()) {
        QJsonArray extras;
        for (int i = 0; i < cfg.extraBindings.size(); ++i) {
            extras.append(encodeDualNet(cfg.extraBindings.at(i)));
        }
        o.insert(sKey("extraBindings"), extras);
    }
    o.insert(sKey("nodeAbFlag"), i64Val(cfg.nodeAbFlag));
    o.insert(sKey("deviceName"), cfg.deviceName);
    if (!cfg.deviceNameB.isEmpty()) o.insert(sKey("deviceNameB"), cfg.deviceNameB);
    o.insert(sKey("commonAddress"), cfg.commonAddress);
    o.insert(sKey("slaveAddress"), cfg.slaveAddress);
    QJsonObject to;
    to.insert(sKey("ackMs"), cfg.timeout.ackTimeoutMs);
    to.insert(sKey("ackDelayMs"), cfg.timeout.ackDelayMs);
    to.insert(sKey("idleMs"), cfg.timeout.idleTimeoutMs);
    to.insert(sKey("retry"), cfg.timeout.retryLimit);
    o.insert(sKey("timeout"), to);
    o.insert(sKey("controlTimeoutMs"), cfg.controlTimeoutMs);

    QJsonObject i104;
    i104.insert(sKey("isolation"), static_cast<int>(cfg.iec104.isolation));
    i104.insert(sKey("gi"), cfg.iec104.giPeriodSec);
    i104.insert(sKey("ci"), cfg.iec104.ciPeriodSec);
    i104.insert(sKey("cs"), cfg.iec104.csPeriodSec);
    i104.insert(sKey("qcc"), cfg.iec104.qcc);
    i104.insert(sKey("cp56Local"), cfg.iec104.cp56Local);
    i104.insert(sKey("oneWay"), cfg.iec104.oneWayTimeoutSec);
    o.insert(sKey("iec104"), i104);

    if (cfg.kind == PortKind::Iec61850 || cfg.iec61850.unitId != 0) {
        o.insert(sKey("iec61850"), encodeIec61850(cfg.iec61850));
    }

    if (cfg.hostId != 0) o.insert(sKey("hostId"), i64Val(cfg.hostId));
    if (cfg.forwardTableNo != 0) o.insert(sKey("forwardTableNo"), i64Val(cfg.forwardTableNo));
    o.insert(sKey("fullScaleCode"), cfg.fullScaleCode);
    if (!cfg.allowedMasterIps.isEmpty()) {
        o.insert(sKey("allowedMasterIps"), encodeStringList(cfg.allowedMasterIps));
    }
    if (cfg.controlEnableYxId != 0) {
        o.insert(sKey("controlEnableYxId"), i64Val(cfg.controlEnableYxId));
        o.insert(sKey("controlEnableYxState"), cfg.controlEnableYxState);
    }
    if (cfg.yxAddrBase != 0) o.insert(sKey("yxAddrBase"), cfg.yxAddrBase);
    if (cfg.ycAddrBase != 0) o.insert(sKey("ycAddrBase"), cfg.ycAddrBase);
    if (cfg.ymAddrBase != 0) o.insert(sKey("ymAddrBase"), cfg.ymAddrBase);
    if (cfg.ykAddrBase != 0) o.insert(sKey("ykAddrBase"), cfg.ykAddrBase);
    o.insert(sKey("forwardSubstituted"), cfg.forwardSubstituted);
    if (!cfg.channelName.isEmpty()) o.insert(sKey("channelName"), cfg.channelName);

    o.insert(sKey("mbDigFc"), cfg.modbusDigitalFunction);
    o.insert(sKey("mbAnaFc"), cfg.modbusAnalogFunction);
    o.insert(sKey("mbAnaType"), static_cast<int>(cfg.modbusAnalogType));
    o.insert(sKey("mbWordSwap"), cfg.modbusWordSwap);
    o.insert(sKey("mbByteOrder"), static_cast<int>(cfg.modbusByteOrder));
    o.insert(sKey("mbBlockRead"), cfg.modbusBlockRead);
    o.insert(sKey("mbFrameIntv"), cfg.modbusFrameIntervalMs);
    o.insert(sKey("mbCsPeriod"), cfg.modbusCsPeriodSec);
    if (!cfg.modbusUnits.isEmpty()) {
        QJsonArray units;
        for (int i = 0; i < cfg.modbusUnits.size(); ++i) {
            QJsonObject u;
            u.insert(sKey("unitId"), i64Val(cfg.modbusUnits.at(i).unitId));
            u.insert(sKey("slave"), cfg.modbusUnits.at(i).slaveAddress);
            u.insert(sKey("rules"), encodeStringList(cfg.modbusUnits.at(i).model.rawRules));
            units.append(u);
        }
        o.insert(sKey("modbusUnits"), units);
    }

    o.insert(sKey("ctrlBurst"), cfg.ctrlBurst);
    o.insert(sKey("pollGuardMs"), cfg.pollGuardMs);
    o.insert(sKey("manualHoldMs"), cfg.manualHoldMs);
    o.insert(sKey("ctrlQueueLimit"), cfg.ctrlQueueLimit);
    o.insert(sKey("defaultSetpointType"), cfg.defaultSetpointType);
    o.insert(sKey("defaultSetpointSbo"), cfg.defaultSetpointSbo);

    QJsonArray pts;
    for (int i = 0; i < cfg.points.size(); ++i) {
        pts.append(encodePointBinding(cfg.points.at(i)));
    }
    o.insert(sKey("points"), pts);

    QJsonArray ctrls;
    for (int i = 0; i < cfg.controls.size(); ++i) {
        ctrls.append(encodeControlBinding(cfg.controls.at(i)));
    }
    o.insert(sKey("controls"), ctrls);
    return o;
}

PortConfig decodePortConfig(const QJsonObject& o)
{
    PortConfig cfg;
    cfg.kind = static_cast<PortKind>(readInt(o, "kind", 0));
    cfg.port = decodeCommPortLink(o.value(sKey("port")).toObject());
    cfg.binding = decodeDualNet(o.value(sKey("binding")).toObject());
    const QJsonArray extras = o.value(sKey("extraBindings")).toArray();
    for (int i = 0; i < extras.size(); ++i) {
        cfg.extraBindings.append(decodeDualNet(extras.at(i).toObject()));
    }
    cfg.nodeAbFlag = readI64(o, "nodeAbFlag", -1);
    cfg.deviceName = readStr(o, "deviceName");
    cfg.deviceNameB = readStr(o, "deviceNameB");
    cfg.commonAddress = readInt(o, "commonAddress", 0);
    cfg.slaveAddress = readInt(o, "slaveAddress", 0);
    const QJsonObject to = o.value(sKey("timeout")).toObject();
    if (!to.isEmpty()) {
        cfg.timeout.ackTimeoutMs = readInt(to, "ackMs", cfg.timeout.ackTimeoutMs);
        cfg.timeout.ackDelayMs = readInt(to, "ackDelayMs", cfg.timeout.ackDelayMs);
        cfg.timeout.idleTimeoutMs = readInt(to, "idleMs", cfg.timeout.idleTimeoutMs);
        cfg.timeout.retryLimit = readInt(to, "retry", cfg.timeout.retryLimit);
    }
    cfg.controlTimeoutMs = readInt(o, "controlTimeoutMs", kDefaultOperTimeoutMs);
    const QJsonObject i104 = o.value(sKey("iec104")).toObject();
    if (!i104.isEmpty()) {
        cfg.iec104.isolation = static_cast<Isolation>(readInt(i104, "isolation", 0));
        cfg.iec104.giPeriodSec = readInt(i104, "gi", -1);
        cfg.iec104.ciPeriodSec = readInt(i104, "ci", -1);
        cfg.iec104.csPeriodSec = readInt(i104, "cs", -1);
        cfg.iec104.qcc = readInt(i104, "qcc", 5);
        cfg.iec104.cp56Local = readBool(i104, "cp56Local", true);
        cfg.iec104.oneWayTimeoutSec = readInt(i104, "oneWay", 180);
    }
    if (o.contains(sKey("iec61850"))) {
        cfg.iec61850 = decodeIec61850(o.value(sKey("iec61850")).toObject());
    }
    cfg.hostId = readI64(o, "hostId", 0);
    cfg.forwardTableNo = readI64(o, "forwardTableNo", 0);
    cfg.fullScaleCode = readInt(o, "fullScaleCode", 32767);
    cfg.allowedMasterIps = decodeStringList(o.value(sKey("allowedMasterIps")).toArray());
    cfg.controlEnableYxId = readI64(o, "controlEnableYxId", 0);
    cfg.controlEnableYxState = readInt(o, "controlEnableYxState", 1);
    cfg.yxAddrBase = readInt(o, "yxAddrBase", 0);
    cfg.ycAddrBase = readInt(o, "ycAddrBase", 0);
    cfg.ymAddrBase = readInt(o, "ymAddrBase", 0);
    cfg.ykAddrBase = readInt(o, "ykAddrBase", 0);
    cfg.forwardSubstituted = readBool(o, "forwardSubstituted", true);
    cfg.channelName = readStr(o, "channelName");
    cfg.modbusDigitalFunction = readInt(o, "mbDigFc", 0);
    cfg.modbusAnalogFunction = readInt(o, "mbAnaFc", 0);
    cfg.modbusAnalogType = static_cast<ModbusDataType>(readInt(o, "mbAnaType", 1));
    cfg.modbusWordSwap = readBool(o, "mbWordSwap", false);
    cfg.modbusByteOrder = static_cast<protocol::ModbusByteOrder>(readInt(o, "mbByteOrder", 0));
    cfg.modbusBlockRead = readBool(o, "mbBlockRead", true);
    cfg.modbusFrameIntervalMs = readInt(o, "mbFrameIntv", 0);
    cfg.modbusCsPeriodSec = readInt(o, "mbCsPeriod", -1);
    const QJsonArray mbUnits = o.value(sKey("modbusUnits")).toArray();
    for (int i = 0; i < mbUnits.size(); ++i) {
        const QJsonObject u = mbUnits.at(i).toObject();
        ModbusUnitRuntime rt;
        rt.unitId = readI64(u, "unitId", 0);
        rt.slaveAddress = readInt(u, "slave", 1);
        const QStringList rules = decodeStringList(u.value(sKey("rules")).toArray());
        if (!rules.isEmpty()) {
            protocol::parseModbusModelText(rules.join(QLatin1Char(';')), &rt.model, false);
        }
        cfg.modbusUnits.append(rt);
    }
    cfg.ctrlBurst = readInt(o, "ctrlBurst", kDefaultCtrlBurst);
    cfg.pollGuardMs = readInt(o, "pollGuardMs", kDefaultPollGuardMs);
    cfg.manualHoldMs = readInt(o, "manualHoldMs", kDefaultManualHoldMs);
    cfg.ctrlQueueLimit = readInt(o, "ctrlQueueLimit", kDefaultCtrlQueueLimit);
    cfg.defaultSetpointType = readInt(o, "defaultSetpointType", 6);
    cfg.defaultSetpointSbo = readBool(o, "defaultSetpointSbo", false);

    const QJsonArray pts = o.value(sKey("points")).toArray();
    cfg.points.reserve(pts.size());
    for (int i = 0; i < pts.size(); ++i) {
        cfg.points.append(decodePointBinding(pts.at(i).toObject()));
    }
    const QJsonArray ctrls = o.value(sKey("controls")).toArray();
    cfg.controls.reserve(ctrls.size());
    for (int i = 0; i < ctrls.size(); ++i) {
        cfg.controls.append(decodeControlBinding(ctrls.at(i).toObject()));
    }
    return cfg;
}

QJsonObject encodeWfTables(const wf::WfTables& wf)
{
    QJsonObject o;
    if (!wf.sysInfo.isEmpty()) {
        const arp::SYSINFOTABLE& s = wf.sysInfo.first();
        QJsonObject so;
        so.insert(sKey("ISWFEXIST"), i64Val(s.ISWFEXIST));
        so.insert(sKey("WFLOCK"), i64Val(s.WFLOCK));
        so.insert(sKey("WFTYPE"), i64Val(s.WFTYPE));
        so.insert(sKey("OPERTIMEOUT"), i64Val(s.OPERTIMEOUT));
        o.insert(sKey("sysInfo"), so);
    }
    if (!wf.sysParams.isEmpty()) {
        const arp::CFGWFSYSPARAM& p = wf.sysParams.first();
        QJsonObject po;
        po.insert(sKey("ID"), i64Val(p.ID));
        po.insert(sKey("ISWFFORCEDINTO"), i64Val(p.ISWFFORCEDINTO));
        o.insert(sKey("sysParam"), po);
    }
    QJsonArray rules;
    for (int i = 0; i < wf.rules.size(); ++i) {
        const arp::CFGWFRULE& r = wf.rules.at(i);
        QJsonObject ro;
        ro.insert(sKey("ID"), i64Val(r.ID));
        ro.insert(sKey("RULEID"), i64Val(r.RULEID));
        ro.insert(sKey("SITEID"), i64Val(r.SITEID));
        ro.insert(sKey("WFEQUIPSN"), r.WFEQUIPSN);
        ro.insert(sKey("RULETYPE"), i64Val(r.RULETYPE));
        ro.insert(sKey("WFEXP"), r.WFEXP);
        ro.insert(sKey("VALID"), i64Val(r.VALID));
        rules.append(ro);
    }
    o.insert(sKey("rules"), rules);
    QJsonArray warns;
    for (int i = 0; i < wf.warningTypes.size(); ++i) {
        const arp::CFGWFRULEWARNINGTYPE& w = wf.warningTypes.at(i);
        QJsonObject wo;
        wo.insert(sKey("WARNINGCODE"), i64Val(w.WARNINGCODE));
        wo.insert(sKey("WARNINGINFO"), w.WARNINGINFO);
        warns.append(wo);
    }
    o.insert(sKey("warningTypes"), warns);
    QJsonArray bays;
    for (int i = 0; i < wf.bays.size(); ++i) {
        QJsonObject bo;
        bo.insert(sKey("BAYID"), i64Val(wf.bays.at(i).BAYID));
        bo.insert(sKey("SITEID"), i64Val(wf.bays.at(i).SITEID));
        bo.insert(sKey("BAYNAME"), wf.bays.at(i).BAYNAME);
        bo.insert(sKey("BAYWFLOCKYXID"), i64Val(wf.bays.at(i).BAYWFLOCKYXID));
        bays.append(bo);
    }
    o.insert(sKey("bays"), bays);
    QJsonArray equips;
    for (int i = 0; i < wf.equips.size(); ++i) {
        QJsonObject eo;
        eo.insert(sKey("EQUIPID"), i64Val(wf.equips.at(i).EQUIPID));
        eo.insert(sKey("BAYID"), i64Val(wf.equips.at(i).BAYID));
        eo.insert(sKey("EQUIPNAME"), wf.equips.at(i).EQUIPNAME);
        eo.insert(sKey("WFEQUIPSN"), wf.equips.at(i).WFEQUIPSN);
        equips.append(eo);
    }
    o.insert(sKey("equips"), equips);
    QJsonArray digitals;
    for (int i = 0; i < wf.digitals.size(); ++i) {
        QJsonObject d;
        d.insert(sKey("YXSIGNALID"), i64Val(wf.digitals.at(i).YXSIGNALID));
        d.insert(sKey("EQUIPID"), i64Val(wf.digitals.at(i).EQUIPID));
        d.insert(sKey("LINKCTRLID"), i64Val(wf.digitals.at(i).LINKCTRLID));
        digitals.append(d);
    }
    o.insert(sKey("digitals"), digitals);
    QJsonArray controls;
    for (int i = 0; i < wf.controls.size(); ++i) {
        QJsonObject c;
        c.insert(sKey("CTRLSIGNALID"), i64Val(wf.controls.at(i).CTRLSIGNALID));
        c.insert(sKey("CTRLSIGNALNAME"), wf.controls.at(i).CTRLSIGNALNAME);
        c.insert(sKey("SITEID"), i64Val(wf.controls.at(i).SITEID));
        c.insert(sKey("BAYID"), i64Val(wf.controls.at(i).BAYID));
        c.insert(sKey("EQUIPID"), i64Val(wf.controls.at(i).EQUIPID));
        c.insert(sKey("NEEDWFCHECK"), i64Val(wf.controls.at(i).NEEDWFCHECK));
        c.insert(sKey("CLOSERULEID"), i64Val(wf.controls.at(i).CLOSERULEID));
        c.insert(sKey("TRIPRULEID"), i64Val(wf.controls.at(i).TRIPRULEID));
        controls.append(c);
    }
    o.insert(sKey("controls"), controls);
    QJsonArray signModels;
    for (int i = 0; i < wf.signModels.size(); ++i) {
        QJsonObject sm;
        sm.insert(sKey("SIGNID"), i64Val(wf.signModels.at(i).SIGNID));
        sm.insert(sKey("SIGNNAME"), wf.signModels.at(i).SIGNNAME);
        sm.insert(sKey("BANOBJECT"), i64Val(wf.signModels.at(i).BANOBJECT));
        sm.insert(sKey("BANTYPE"), i64Val(wf.signModels.at(i).BANTYPE));
        signModels.append(sm);
    }
    o.insert(sKey("signModels"), signModels);
    QJsonArray signs;
    for (int i = 0; i < wf.activeSigns.size(); ++i) {
        QJsonObject as;
        as.insert(sKey("ID"), i64Val(wf.activeSigns.at(i).ID));
        as.insert(sKey("MODELID"), i64Val(wf.activeSigns.at(i).MODELID));
        as.insert(sKey("EQUIPID"), i64Val(wf.activeSigns.at(i).EQUIPID));
        as.insert(sKey("CREATEPERSON"), wf.activeSigns.at(i).CREATEPERSON);
        as.insert(sKey("SIGNONLINE"), i64Val(wf.activeSigns.at(i).SIGNONLINE));
        signs.append(as);
    }
    o.insert(sKey("activeSigns"), signs);
    return o;
}

wf::WfTables decodeWfTables(const QJsonObject& o)
{
    wf::WfTables wf;
    if (o.contains(sKey("sysInfo"))) {
        const QJsonObject so = o.value(sKey("sysInfo")).toObject();
        arp::SYSINFOTABLE s;
        s.ISWFEXIST = readI64(so, "ISWFEXIST", 0);
        s.WFLOCK = readI64(so, "WFLOCK", 0);
        s.WFTYPE = readI64(so, "WFTYPE", 0);
        s.OPERTIMEOUT = readI64(so, "OPERTIMEOUT", 15);
        wf.sysInfo.append(s);
    }
    if (o.contains(sKey("sysParam"))) {
        const QJsonObject po = o.value(sKey("sysParam")).toObject();
        arp::CFGWFSYSPARAM p;
        p.ID = readI64(po, "ID", 1);
        p.ISWFFORCEDINTO = readI64(po, "ISWFFORCEDINTO", 0);
        wf.sysParams.append(p);
    }
    const QJsonArray rules = o.value(sKey("rules")).toArray();
    for (int i = 0; i < rules.size(); ++i) {
        const QJsonObject ro = rules.at(i).toObject();
        arp::CFGWFRULE r;
        r.ID = readI64(ro, "ID", 0);
        r.RULEID = readI64(ro, "RULEID", 0);
        r.SITEID = readI64(ro, "SITEID", 0);
        r.WFEQUIPSN = readStr(ro, "WFEQUIPSN");
        r.RULETYPE = readI64(ro, "RULETYPE", 0);
        r.WFEXP = readStr(ro, "WFEXP");
        r.VALID = readI64(ro, "VALID", 1);
        wf.rules.append(r);
    }
    const QJsonArray warns = o.value(sKey("warningTypes")).toArray();
    for (int i = 0; i < warns.size(); ++i) {
        const QJsonObject wo = warns.at(i).toObject();
        arp::CFGWFRULEWARNINGTYPE w;
        w.WARNINGCODE = readI64(wo, "WARNINGCODE", 0);
        w.WARNINGINFO = readStr(wo, "WARNINGINFO");
        wf.warningTypes.append(w);
    }
    const QJsonArray bays = o.value(sKey("bays")).toArray();
    for (int i = 0; i < bays.size(); ++i) {
        const QJsonObject bo = bays.at(i).toObject();
        arp::CFGBAY b;
        b.BAYID = readI64(bo, "BAYID", 0);
        b.SITEID = readI64(bo, "SITEID", 0);
        b.BAYNAME = readStr(bo, "BAYNAME");
        b.BAYWFLOCKYXID = readI64(bo, "BAYWFLOCKYXID", -1);
        wf.bays.append(b);
    }
    const QJsonArray equips = o.value(sKey("equips")).toArray();
    for (int i = 0; i < equips.size(); ++i) {
        const QJsonObject eo = equips.at(i).toObject();
        arp::CFGEQUIP e;
        e.EQUIPID = readI64(eo, "EQUIPID", 0);
        e.BAYID = readI64(eo, "BAYID", 0);
        e.EQUIPNAME = readStr(eo, "EQUIPNAME");
        e.WFEQUIPSN = readStr(eo, "WFEQUIPSN");
        wf.equips.append(e);
    }
    const QJsonArray digitals = o.value(sKey("digitals")).toArray();
    for (int i = 0; i < digitals.size(); ++i) {
        const QJsonObject d = digitals.at(i).toObject();
        arp::RTDIGITAL row;
        row.YXSIGNALID = readI64(d, "YXSIGNALID", 0);
        row.EQUIPID = readI64(d, "EQUIPID", 0);
        row.LINKCTRLID = readI64(d, "LINKCTRLID", 0);
        wf.digitals.append(row);
    }
    const QJsonArray controls = o.value(sKey("controls")).toArray();
    for (int i = 0; i < controls.size(); ++i) {
        const QJsonObject c = controls.at(i).toObject();
        arp::RTCONTROL row;
        row.CTRLSIGNALID = readI64(c, "CTRLSIGNALID", 0);
        row.CTRLSIGNALNAME = readStr(c, "CTRLSIGNALNAME");
        row.SITEID = readI64(c, "SITEID", 0);
        row.BAYID = readI64(c, "BAYID", 0);
        row.EQUIPID = readI64(c, "EQUIPID", 0);
        row.NEEDWFCHECK = readI64(c, "NEEDWFCHECK", 0);
        row.CLOSERULEID = readI64(c, "CLOSERULEID", 0);
        row.TRIPRULEID = readI64(c, "TRIPRULEID", 0);
        wf.controls.append(row);
    }
    const QJsonArray signModels = o.value(sKey("signModels")).toArray();
    for (int i = 0; i < signModels.size(); ++i) {
        const QJsonObject sm = signModels.at(i).toObject();
        arp::CFGSIGNMODEL m;
        m.SIGNID = readI64(sm, "SIGNID", 0);
        m.SIGNNAME = readStr(sm, "SIGNNAME");
        m.BANOBJECT = readI64(sm, "BANOBJECT", 0);
        m.BANTYPE = readI64(sm, "BANTYPE", 0);
        wf.signModels.append(m);
    }
    const QJsonArray signs = o.value(sKey("activeSigns")).toArray();
    for (int i = 0; i < signs.size(); ++i) {
        const QJsonObject as = signs.at(i).toObject();
        arp::HISSIGNDATA s;
        s.ID = readI64(as, "ID", 0);
        s.MODELID = readI64(as, "MODELID", 0);
        s.EQUIPID = readI64(as, "EQUIPID", 0);
        s.CREATEPERSON = readStr(as, "CREATEPERSON");
        s.SIGNONLINE = readI64(as, "SIGNONLINE", 1);
        wf.activeSigns.append(s);
    }
    return wf;
}

QJsonObject encodeIdNameMap(const QMap<qint64, QString>& m)
{
    QJsonObject o;
    for (QMap<qint64, QString>::const_iterator it = m.constBegin(); it != m.constEnd(); ++it) {
        o.insert(QString::number(it.key()), it.value());
    }
    return o;
}

QMap<qint64, QString> decodeIdNameMap(const QJsonObject& o)
{
    QMap<qint64, QString> m;
    for (QJsonObject::const_iterator it = o.constBegin(); it != o.constEnd(); ++it) {
        bool ok = false;
        const qint64 id = it.key().toLongLong(&ok);
        if (ok) {
            m.insert(id, it.value().toString());
        }
    }
    return m;
}

QJsonObject encodeCatalog(const FepCatalog& cat)
{
    QJsonObject o;
    o.insert(sKey("sites"), encodeIdNameMap(cat.sites));
    o.insert(sKey("bays"), encodeIdNameMap(cat.bays));
    o.insert(sKey("valueUnits"), encodeIdNameMap(cat.valueUnits));
    QJsonArray units;
    for (int i = 0; i < cat.units.size(); ++i) {
        QJsonObject u;
        u.insert(sKey("id"), i64Val(cat.units.at(i).unitId));
        u.insert(sKey("name"), cat.units.at(i).unitName);
        u.insert(sKey("siteId"), i64Val(cat.units.at(i).siteId));
        units.append(u);
    }
    o.insert(sKey("units"), units);
    QJsonArray ports;
    for (int i = 0; i < cat.ports.size(); ++i) {
        const FepCatalogPort& p = cat.ports.at(i);
        QJsonObject po;
        po.insert(sKey("portId"), i64Val(p.portId));
        po.insert(sKey("name"), p.name);
        po.insert(sKey("protocolName"), p.protocolName);
        po.insert(sKey("usage"), p.usage);
        po.insert(sKey("node"), i64Val(p.node));
        po.insert(sKey("nodeName"), p.nodeName);
        po.insert(sKey("board"), i64Val(p.board));
        po.insert(sKey("boardName"), p.boardName);
        po.insert(sKey("boardOrder"), i64Val(p.boardOrder));
        po.insert(sKey("order"), i64Val(p.order));
        po.insert(sKey("opened"), p.opened);
        ports.append(po);
    }
    o.insert(sKey("ports"), ports);
    QJsonArray analogs;
    for (int i = 0; i < cat.analogs.size(); ++i) {
        const FepCatalogAnalog& a = cat.analogs.at(i);
        QJsonObject ao;
        ao.insert(sKey("id"), i64Val(a.signalId));
        ao.insert(sKey("name"), a.signalName);
        ao.insert(sKey("siteId"), i64Val(a.siteId));
        ao.insert(sKey("bayId"), i64Val(a.bayId));
        ao.insert(sKey("unitId"), i64Val(a.unitId));
        ao.insert(sKey("pointId"), i64Val(a.pointId));
        ao.insert(sKey("valUnitId"), i64Val(a.valUnitId));
        ao.insert(sKey("alarmTop"), a.alarmTop);
        ao.insert(sKey("alarmBottom"), a.alarmBottom);
        ao.insert(sKey("scale"), a.scale);
        ao.insert(sKey("scope"), a.scope);
        analogs.append(ao);
    }
    o.insert(sKey("analogs"), analogs);
    QJsonArray digitals;
    for (int i = 0; i < cat.digitals.size(); ++i) {
        const FepCatalogDigital& d = cat.digitals.at(i);
        QJsonObject dobj;
        dobj.insert(sKey("id"), i64Val(d.signalId));
        dobj.insert(sKey("name"), d.signalName);
        dobj.insert(sKey("siteId"), i64Val(d.siteId));
        dobj.insert(sKey("bayId"), i64Val(d.bayId));
        dobj.insert(sKey("unitId"), i64Val(d.unitId));
        dobj.insert(sKey("pointId"), i64Val(d.pointId));
        digitals.append(dobj);
    }
    o.insert(sKey("digitals"), digitals);
    QJsonArray powers;
    for (int i = 0; i < cat.powers.size(); ++i) {
        const FepCatalogPower& p = cat.powers.at(i);
        QJsonObject po;
        po.insert(sKey("id"), i64Val(p.signalId));
        po.insert(sKey("name"), p.signalName);
        po.insert(sKey("siteId"), i64Val(p.siteId));
        po.insert(sKey("bayId"), i64Val(p.bayId));
        po.insert(sKey("unitId"), i64Val(p.unitId));
        po.insert(sKey("pointId"), i64Val(p.pointId));
        powers.append(po);
    }
    o.insert(sKey("powers"), powers);
    QJsonArray controls;
    for (int i = 0; i < cat.controls.size(); ++i) {
        const FepCatalogControl& c = cat.controls.at(i);
        QJsonObject co;
        co.insert(sKey("id"), i64Val(c.signalId));
        co.insert(sKey("name"), c.signalName);
        co.insert(sKey("siteId"), i64Val(c.siteId));
        co.insert(sKey("bayId"), i64Val(c.bayId));
        co.insert(sKey("unitId"), i64Val(c.unitId));
        co.insert(sKey("closePointId"), i64Val(c.closePointId));
        co.insert(sKey("controlType"), i64Val(c.controlType));
        controls.append(co);
    }
    o.insert(sKey("controls"), controls);
    return o;
}

FepCatalog decodeCatalog(const QJsonObject& o)
{
    FepCatalog cat;
    cat.sites = decodeIdNameMap(o.value(sKey("sites")).toObject());
    cat.bays = decodeIdNameMap(o.value(sKey("bays")).toObject());
    cat.valueUnits = decodeIdNameMap(o.value(sKey("valueUnits")).toObject());
    const QJsonArray units = o.value(sKey("units")).toArray();
    for (int i = 0; i < units.size(); ++i) {
        const QJsonObject u = units.at(i).toObject();
        FepCatalogUnit item;
        item.unitId = readI64(u, "id", 0);
        item.unitName = readStr(u, "name");
        item.siteId = readI64(u, "siteId", 0);
        cat.units.append(item);
    }
    const QJsonArray ports = o.value(sKey("ports")).toArray();
    for (int i = 0; i < ports.size(); ++i) {
        const QJsonObject po = ports.at(i).toObject();
        FepCatalogPort p;
        p.portId = readI64(po, "portId", 0);
        p.name = readStr(po, "name");
        p.protocolName = readStr(po, "protocolName");
        p.usage = readStr(po, "usage");
        p.node = readI64(po, "node", -1);
        p.nodeName = readStr(po, "nodeName");
        p.board = readI64(po, "board", -1);
        p.boardName = readStr(po, "boardName");
        p.boardOrder = readI64(po, "boardOrder", 0);
        p.order = readI64(po, "order", 0);
        p.opened = readBool(po, "opened", true);
        cat.ports.append(p);
    }
    const QJsonArray analogs = o.value(sKey("analogs")).toArray();
    for (int i = 0; i < analogs.size(); ++i) {
        const QJsonObject ao = analogs.at(i).toObject();
        FepCatalogAnalog a;
        a.signalId = readI64(ao, "id", 0);
        a.signalName = readStr(ao, "name");
        a.siteId = readI64(ao, "siteId", 0);
        a.bayId = readI64(ao, "bayId", 0);
        a.unitId = readI64(ao, "unitId", 0);
        a.pointId = readI64(ao, "pointId", 0);
        a.valUnitId = readI64(ao, "valUnitId", 0);
        a.alarmTop = readDouble(ao, "alarmTop", 0.0);
        a.alarmBottom = readDouble(ao, "alarmBottom", 0.0);
        a.scale = readDouble(ao, "scale", 0.0);
        a.scope = readDouble(ao, "scope", 0.0);
        cat.analogs.append(a);
    }
    const QJsonArray digitals = o.value(sKey("digitals")).toArray();
    for (int i = 0; i < digitals.size(); ++i) {
        const QJsonObject dobj = digitals.at(i).toObject();
        FepCatalogDigital d;
        d.signalId = readI64(dobj, "id", 0);
        d.signalName = readStr(dobj, "name");
        d.siteId = readI64(dobj, "siteId", 0);
        d.bayId = readI64(dobj, "bayId", 0);
        d.unitId = readI64(dobj, "unitId", 0);
        d.pointId = readI64(dobj, "pointId", 0);
        cat.digitals.append(d);
    }
    const QJsonArray powers = o.value(sKey("powers")).toArray();
    for (int i = 0; i < powers.size(); ++i) {
        const QJsonObject po = powers.at(i).toObject();
        FepCatalogPower p;
        p.signalId = readI64(po, "id", 0);
        p.signalName = readStr(po, "name");
        p.siteId = readI64(po, "siteId", 0);
        p.bayId = readI64(po, "bayId", 0);
        p.unitId = readI64(po, "unitId", 0);
        p.pointId = readI64(po, "pointId", 0);
        cat.powers.append(p);
    }
    const QJsonArray controls = o.value(sKey("controls")).toArray();
    for (int i = 0; i < controls.size(); ++i) {
        const QJsonObject co = controls.at(i).toObject();
        FepCatalogControl c;
        c.signalId = readI64(co, "id", 0);
        c.signalName = readStr(co, "name");
        c.siteId = readI64(co, "siteId", 0);
        c.bayId = readI64(co, "bayId", 0);
        c.unitId = readI64(co, "unitId", 0);
        c.closePointId = readI64(co, "closePointId", 0);
        c.controlType = readI64(co, "controlType", 0);
        cat.controls.append(c);
    }
    return cat;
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

QByteArray FepBundle::encode(QString* sha256Hex) const
{
    QJsonObject root;
    QJsonObject m;
    m.insert(sKey("formatVersion"), meta.formatVersion);
    m.insert(sKey("bundleId"), meta.bundleId);
    m.insert(sKey("nodeAliaId"), i64Val(meta.nodeAliaId));
    m.insert(sKey("nodeName"), meta.nodeName);
    m.insert(sKey("dbConfigVersion"), i64Val(meta.dbConfigVersion));
    m.insert(sKey("publishedAtUtc"), meta.publishedAtUtc);
    m.insert(sKey("publisher"), meta.publisher);
    m.insert(sKey("note"), meta.note);
    root.insert(sKey("meta"), m);

    QJsonObject cap;
    cap.insert(sKey("analogPoints"), capacity.analogPoints);
    cap.insert(sKey("digitalPoints"), capacity.digitalPoints);
    cap.insert(sKey("powerPoints"), capacity.powerPoints);
    cap.insert(sKey("ycQueue"), capacity.ycQueue);
    cap.insert(sKey("yxQueue"), capacity.yxQueue);
    cap.insert(sKey("soeQueue"), capacity.soeQueue);
    cap.insert(sKey("commandQueue"), capacity.commandQueue);
    cap.insert(sKey("controlResultQueue"), capacity.controlResultQueue);
    cap.insert(sKey("controlDownQueue"), capacity.controlDownQueue);
    cap.insert(sKey("ackQueue"), capacity.ackQueue);
    cap.insert(sKey("ymQueue"), capacity.ymQueue);
    cap.insert(sKey("manualQueue"), capacity.manualQueue);
    cap.insert(sKey("autoSetpointSlots"), capacity.autoSetpointSlots);
    cap.insert(sKey("virtualDownQueue"), capacity.virtualDownQueue);
    root.insert(sKey("capacity"), cap);

    QJsonArray nodesArr;
    for (int i = 0; i < nodes.size(); ++i) {
        const FepNodeEndpoint& n = nodes.at(i);
        QJsonObject no;
        no.insert(sKey("nodeId"), i64Val(n.nodeId));
        no.insert(sKey("nodeAliaId"), i64Val(n.nodeAliaId));
        no.insert(sKey("nodeName"), n.nodeName);
        no.insert(sKey("nodeAliaName"), n.nodeAliaName);
        no.insert(sKey("nodeType"), i64Val(n.nodeType));
        no.insert(sKey("hostSlaveProp"), i64Val(n.hostSlaveProp));
        no.insert(sKey("addressA"), n.addressA);
        no.insert(sKey("addressB"), n.addressB);
        no.insert(sKey("bDoubleNet"), n.bDoubleNet);
        no.insert(sKey("abFlag"), i64Val(n.abFlag));
        nodesArr.append(no);
    }
    root.insert(sKey("nodes"), nodesArr);

    QJsonArray portsArr;
    for (int i = 0; i < ports.size(); ++i) {
        portsArr.append(encodePortConfig(ports.at(i)));
    }
    root.insert(sKey("ports"), portsArr);

    QJsonArray fwdsArr;
    for (int i = 0; i < forwards.size(); ++i) {
        fwdsArr.append(encodePortConfig(forwards.at(i)));
    }
    root.insert(sKey("forwards"), fwdsArr);

    if (hasWfTables) {
        root.insert(sKey("wf"), encodeWfTables(wfTables));
    }
    root.insert(sKey("catalog"), encodeCatalog(catalog));

    const QByteArray jsonBytes = QJsonDocument(root).toJson(QJsonDocument::Compact);
    const QByteArray digest = QCryptographicHash::hash(jsonBytes, QCryptographicHash::Sha256);
    if (sha256Hex != nullptr) {
        *sha256Hex = QString::fromLatin1(digest.toHex());
    }
    const QByteArray compressed = qCompress(jsonBytes, 6);
    QByteArray out;
    out.reserve(kBundleHeaderBytes + compressed.size());
    out.append(kBundleMagic, 8);
    out.append(digest);
    out.append(compressed);
    return out;
}

bool FepBundle::decode(const QByteArray& rawBytes, FepBundle* out, QString* error)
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
    QByteArray jsonBytes;
    QString computedShaHex;
    if (rawBytes.size() >= kBundleHeaderBytes
        && std::memcmp(rawBytes.constData(), kBundleMagic, 8) == 0) {
        const QByteArray expectedDigest = rawBytes.mid(8, 32);
        const QByteArray compressed = rawBytes.mid(kBundleHeaderBytes);
        jsonBytes = qUncompress(compressed);
        if (jsonBytes.isEmpty()) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包解压失败或数据损坏");
            }
            return false;
        }
        const QByteArray actualDigest =
            QCryptographicHash::hash(jsonBytes, QCryptographicHash::Sha256);
        if (actualDigest != expectedDigest) {
            if (error != nullptr) {
                *error = QStringLiteral("前置配置包 SHA-256 校验失败，文件已被篡改或传输截断");
            }
            return false;
        }
        computedShaHex = QString::fromLatin1(actualDigest.toHex());
    } else if (rawBytes.trimmed().startsWith('{')) {
        jsonBytes = rawBytes;
        computedShaHex = QString::fromLatin1(
            QCryptographicHash::hash(jsonBytes, QCryptographicHash::Sha256).toHex());
    } else {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包魔数无效（非 ARPFEP1 格式）");
        }
        return false;
    }

    QJsonParseError parseErr;
    const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &parseErr);
    if (parseErr.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error != nullptr) {
            *error = QStringLiteral("前置配置包 JSON 解析失败：%1").arg(parseErr.errorString());
        }
        return false;
    }
    const QJsonObject root = doc.object();
    const QJsonObject m = root.value(sKey("meta")).toObject();
    FepBundle bundle;
    bundle.meta.formatVersion = readInt(m, "formatVersion", 1);
    if (bundle.meta.formatVersion != 1) {
        if (error != nullptr) {
            *error = QStringLiteral("不支持的前置配置包格式版本：%1").arg(bundle.meta.formatVersion);
        }
        return false;
    }
    bundle.meta.bundleId = readStr(m, "bundleId");
    bundle.meta.nodeAliaId = readI64(m, "nodeAliaId", 0);
    bundle.meta.nodeName = readStr(m, "nodeName");
    bundle.meta.dbConfigVersion = readI64(m, "dbConfigVersion", 0);
    bundle.meta.publishedAtUtc = readStr(m, "publishedAtUtc");
    bundle.meta.publisher = readStr(m, "publisher");
    bundle.meta.note = readStr(m, "note");
    bundle.meta.sha256 = computedShaHex;

    const QJsonObject cap = root.value(sKey("capacity")).toObject();
    if (!cap.isEmpty()) {
        bundle.capacity.analogPoints = readInt(cap, "analogPoints", bundle.capacity.analogPoints);
        bundle.capacity.digitalPoints =
            readInt(cap, "digitalPoints", bundle.capacity.digitalPoints);
        bundle.capacity.powerPoints = readInt(cap, "powerPoints", bundle.capacity.powerPoints);
        bundle.capacity.ycQueue = readInt(cap, "ycQueue", bundle.capacity.ycQueue);
        bundle.capacity.yxQueue = readInt(cap, "yxQueue", bundle.capacity.yxQueue);
        bundle.capacity.soeQueue = readInt(cap, "soeQueue", bundle.capacity.soeQueue);
        bundle.capacity.commandQueue = readInt(cap, "commandQueue", bundle.capacity.commandQueue);
        bundle.capacity.controlResultQueue =
            readInt(cap, "controlResultQueue", bundle.capacity.controlResultQueue);
        bundle.capacity.controlDownQueue =
            readInt(cap, "controlDownQueue", bundle.capacity.controlDownQueue);
        bundle.capacity.ackQueue = readInt(cap, "ackQueue", bundle.capacity.ackQueue);
        bundle.capacity.ymQueue = readInt(cap, "ymQueue", bundle.capacity.ymQueue);
        bundle.capacity.manualQueue = readInt(cap, "manualQueue", bundle.capacity.manualQueue);
        bundle.capacity.autoSetpointSlots =
            readInt(cap, "autoSetpointSlots", bundle.capacity.autoSetpointSlots);
        bundle.capacity.virtualDownQueue =
            readInt(cap, "virtualDownQueue", bundle.capacity.virtualDownQueue);
    }

    const QJsonArray nodesArr = root.value(sKey("nodes")).toArray();
    for (int i = 0; i < nodesArr.size(); ++i) {
        const QJsonObject no = nodesArr.at(i).toObject();
        FepNodeEndpoint ep;
        ep.nodeId = readI64(no, "nodeId", 0);
        ep.nodeAliaId = readI64(no, "nodeAliaId", 0);
        ep.nodeName = readStr(no, "nodeName");
        ep.nodeAliaName = readStr(no, "nodeAliaName");
        ep.nodeType = readI64(no, "nodeType", 0);
        ep.hostSlaveProp = readI64(no, "hostSlaveProp", 0);
        ep.addressA = readStr(no, "addressA");
        ep.addressB = readStr(no, "addressB");
        ep.bDoubleNet = readInt(no, "bDoubleNet", 0);
        ep.abFlag = readI64(no, "abFlag", -1);
        bundle.nodes.append(ep);
    }

    const QJsonArray portsArr = root.value(sKey("ports")).toArray();
    bundle.ports.reserve(portsArr.size());
    for (int i = 0; i < portsArr.size(); ++i) {
        bundle.ports.append(decodePortConfig(portsArr.at(i).toObject()));
    }
    const QJsonArray fwdsArr = root.value(sKey("forwards")).toArray();
    bundle.forwards.reserve(fwdsArr.size());
    for (int i = 0; i < fwdsArr.size(); ++i) {
        bundle.forwards.append(decodePortConfig(fwdsArr.at(i).toObject()));
    }
    if (root.contains(sKey("wf"))) {
        bundle.hasWfTables = true;
        bundle.wfTables = decodeWfTables(root.value(sKey("wf")).toObject());
    }
    bundle.catalog = decodeCatalog(root.value(sKey("catalog")).toObject());
    *out = bundle;
    return true;
}

bool FepBundle::saveToFile(const QString& path, QString* error) const
{
    return writeFileAtomic(path, encode(), error);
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
    bundle.meta.formatVersion = 1;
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
            if (pb.unitId > 0) unitIdSet.insert(pb.unitId);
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
            if (cb.unitId > 0) unitIdSet.insert(cb.unitId);
            if (cb.targetKind == rtdb::SetpointTargetArpSet) {
                setpointSet.insert(cb.ctrlSignalId);
            } else {
                controlSet.insert(cb.ctrlSignalId);
            }
        }
        if (cfg.iec61850.unitId > 0) {
            unitIdSet.insert(cfg.iec61850.unitId);
        }
        const qint64 statusIds[6] = {cfg.binding.aYxId, cfg.binding.bYxId,
                                     cfg.binding.aChannelUsingYxId, cfg.binding.bChannelUsingYxId,
                                     cfg.binding.card1YxId, cfg.binding.card2YxId};
        for (int s = 0; s < 6; ++s) {
            if (statusIds[s] > 0) {
                digitalSet.insert(statusIds[s]);
            }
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
        if (wf::WfConfigLoader().load(db, &bundle.wfTables, &wfErr)) {
            bundle.hasWfTables = true;
        }
    }

    QString sha;
    bundle.encode(&sha);
    bundle.meta.sha256 = sha;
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
        const qint64 statusIds[6] = {cfg.binding.aYxId, cfg.binding.bYxId,
                                     cfg.binding.aChannelUsingYxId, cfg.binding.bChannelUsingYxId,
                                     cfg.binding.card1YxId, cfg.binding.card2YxId};
        for (int s = 0; s < 6; ++s) {
            if (statusIds[s] > 0) {
                ids.push_back(statusIds[s]);
            }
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
