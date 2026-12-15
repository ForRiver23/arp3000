#include "arp/fep/wire_protocol.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDataStream>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMessageAuthenticationCode>
#include <QtCore/QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace arp {
namespace fep {

namespace {

const char kWireMagic[4] = {'A', 'F', 'E', 'P'};
const int kWireHeaderBytes = 28;
const int kHmacBytes = 32;

QString keyOf(const char* s)
{
    return QString::fromLatin1(s);
}

qint64 readJsonI64(const QJsonObject& obj, const char* k, qint64 def = 0)
{
    const QJsonValue v = obj.value(keyOf(k));
    if (v.isString()) {
        bool ok = false;
        const qint64 n = v.toString().toLongLong(&ok);
        return ok ? n : def;
    }
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (!std::isfinite(d) || d < -9223372036854774784.0 || d > 9223372036854774784.0) {
            return def;
        }
        return static_cast<qint64>(d);
    }
    return def;
}

quint64 readJsonU64(const QJsonObject& obj, const char* k, quint64 def = 0)
{
    const QJsonValue v = obj.value(keyOf(k));
    if (v.isString()) {
        bool ok = false;
        const quint64 n = v.toString().toULongLong(&ok);
        return ok ? n : def;
    }
    if (v.isDouble()) {
        const double d = v.toDouble();
        if (!std::isfinite(d) || d < 0.0 || d > 18446744073709549568.0) {
            return def;
        }
        return static_cast<quint64>(d);
    }
    return def;
}

void writeFixedChar(QDataStream& ds, const char* buf, std::size_t cap)
{
    const std::string s = rtdb::utf8Field(buf, cap);
    ds << QByteArray(s.data(), static_cast<int>(s.size()));
}

void readFixedChar(QDataStream& ds, char* buf, std::size_t cap)
{
    QByteArray ba;
    ds >> ba;
    rtdb::copyUtf8Field(std::string(ba.constData(), static_cast<std::size_t>(ba.size())), buf, cap);
}

void writeRawBytes(QDataStream& ds, const std::uint8_t* buf, std::uint16_t len, std::size_t cap)
{
    const std::size_t n = std::min<std::size_t>(len, cap);
    ds << QByteArray(reinterpret_cast<const char*>(buf), static_cast<int>(n));
}

std::uint16_t readRawBytes(QDataStream& ds, std::uint8_t* buf, std::size_t cap)
{
    QByteArray ba;
    ds >> ba;
    return rtdb::copyRawFrame(ba.constData(), static_cast<std::size_t>(ba.size()), buf, cap);
}

}  // namespace

QByteArray envAuthSecret()
{
    return qgetenv("ARP_NETBUS_SECRET");
}

QByteArray encodeFrame(const WireFrame& frame, const QByteArray& authSecret)
{
    const bool useMac = !authSecret.isEmpty();
    const quint32 payloadLen = static_cast<quint32>(frame.payload.size());
    QByteArray out;
    out.resize(kWireHeaderBytes + static_cast<int>(payloadLen) + (useMac ? kHmacBytes : 0));
    char* p = out.data();
    std::memcpy(p, kWireMagic, 4);
    p[4] = static_cast<char>(useMac ? 2 : 1);
    p[5] = static_cast<char>(frame.msgType);
    p[6] = static_cast<char>(frame.plane);
    p[7] = 0;
    qToBigEndian<quint64>(frame.seq, reinterpret_cast<uchar*>(p + 8));
    qToBigEndian<qint64>(frame.nodeAliaId, reinterpret_cast<uchar*>(p + 16));
    qToBigEndian<quint32>(payloadLen, reinterpret_cast<uchar*>(p + 24));
    if (payloadLen > 0) {
        std::memcpy(p + kWireHeaderBytes, frame.payload.constData(), payloadLen);
    }
    if (useMac) {
        const QByteArray mac = QMessageAuthenticationCode::hash(
            QByteArray::fromRawData(p, kWireHeaderBytes + static_cast<int>(payloadLen)), authSecret,
            QCryptographicHash::Sha256);
        std::memcpy(p + kWireHeaderBytes + payloadLen, mac.constData(), kHmacBytes);
    }
    return out;
}

bool extractFrames(QByteArray* rxBuffer, const QByteArray& authSecret,
                   QVector<WireFrame>* outFrames, QString* error)
{
    if (rxBuffer == nullptr || outFrames == nullptr) {
        return false;
    }
    const bool requireMac = !authSecret.isEmpty();
    const int bufSize = rxBuffer->size();
    int offset = 0;
    while (bufSize - offset >= kWireHeaderBytes) {
        const char* p = rxBuffer->constData() + offset;
        if (std::memcmp(p, kWireMagic, 4) != 0) {
            if (error != nullptr) {
                *error = QStringLiteral("前置桥接帧魔数无效");
            }
            return false;
        }
        const quint8 version = static_cast<quint8>(p[4]);
        if (version != 1 && version != 2) {
            if (error != nullptr) {
                *error = QStringLiteral("不支持的前置桥接帧版本：%1").arg(version);
            }
            return false;
        }
        if (requireMac && version != 2) {
            if (error != nullptr) {
                *error = QStringLiteral("前置桥接帧缺少必需的 HMAC-SHA256 认证码");
            }
            return false;
        }
        const quint32 payloadLen = qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(p + 24));
        if (payloadLen > kMaxWirePayloadBytes) {
            if (error != nullptr) {
                *error = QStringLiteral("前置桥接帧载荷超限：%1 字节").arg(payloadLen);
            }
            return false;
        }
        const int totalLen = kWireHeaderBytes + static_cast<int>(payloadLen)
                             + (version == 2 ? kHmacBytes : 0);
        if (bufSize - offset < totalLen) {
            break;
        }
        if (version == 2 && !authSecret.isEmpty()) {
            const QByteArray expected = QMessageAuthenticationCode::hash(
                QByteArray::fromRawData(p, kWireHeaderBytes + static_cast<int>(payloadLen)),
                authSecret, QCryptographicHash::Sha256);
            const QByteArray actual(p + kWireHeaderBytes + payloadLen, kHmacBytes);
            if (expected != actual) {
                if (error != nullptr) {
                    *error = QStringLiteral("前置桥接帧 HMAC-SHA256 认证失败");
                }
                return false;
            }
        }
        WireFrame frame;
        frame.msgType = static_cast<quint8>(p[5]);
        frame.plane = static_cast<quint8>(p[6]);
        frame.seq = qFromBigEndian<quint64>(reinterpret_cast<const uchar*>(p + 8));
        frame.nodeAliaId = qFromBigEndian<qint64>(reinterpret_cast<const uchar*>(p + 16));
        frame.payload = QByteArray(p + kWireHeaderBytes, static_cast<int>(payloadLen));
        outFrames->append(frame);
        offset += totalLen;
    }
    if (offset >= bufSize) {
        rxBuffer->clear();
    } else if (offset > 0) {
        rxBuffer->remove(0, offset);
    }
    return true;
}

QByteArray encodeHello(const HelloInfo& info)
{
    QJsonObject o;
    o.insert(keyOf("nodeAliaId"), QString::number(info.nodeAliaId));
    o.insert(keyOf("nodeName"), info.nodeName);
    o.insert(keyOf("bundleId"), info.bundleId);
    o.insert(keyOf("bundleSha256"), info.bundleSha256);
    o.insert(keyOf("dbConfigVersion"), QString::number(info.dbConfigVersion));
    o.insert(keyOf("publishedAtUtc"), info.publishedAtUtc);
    o.insert(keyOf("publisher"), info.publisher);
    o.insert(keyOf("note"), info.note);
    o.insert(keyOf("plane"), info.plane);
    o.insert(keyOf("portCount"), info.portCount);
    o.insert(keyOf("forwardCount"), info.forwardCount);
    o.insert(keyOf("ownedAnalogCount"), info.ownedAnalogCount);
    o.insert(keyOf("ownedDigitalCount"), info.ownedDigitalCount);
    o.insert(keyOf("ownedPowerCount"), info.ownedPowerCount);
    QJsonArray aIds;
    for (std::size_t i = 0; i < info.ownedAnalogIds.size(); ++i) {
        aIds.append(QString::number(info.ownedAnalogIds[i]));
    }
    o.insert(keyOf("ownedAnalogIds"), aIds);
    QJsonArray dIds;
    for (std::size_t i = 0; i < info.ownedDigitalIds.size(); ++i) {
        dIds.append(QString::number(info.ownedDigitalIds[i]));
    }
    o.insert(keyOf("ownedDigitalIds"), dIds);
    QJsonArray pIds;
    for (std::size_t i = 0; i < info.ownedPowerIds.size(); ++i) {
        pIds.append(QString::number(info.ownedPowerIds[i]));
    }
    o.insert(keyOf("ownedPowerIds"), pIds);
    QJsonArray targets;
    for (std::size_t i = 0; i < info.ownedTargets.size(); ++i) {
        QJsonArray pair;
        pair.append(static_cast<int>(info.ownedTargets[i].targetKind));
        pair.append(QString::number(info.ownedTargets[i].targetId));
        targets.append(pair);
    }
    o.insert(keyOf("ownedTargets"), targets);
    o.insert(keyOf("bootNonce"), QString::number(info.bootNonce));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool decodeHello(const QByteArray& payload, HelloInfo* out)
{
    if (out == nullptr) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject o = doc.object();
    HelloInfo h;
    h.nodeAliaId = readJsonI64(o, "nodeAliaId", 0);
    h.nodeName = o.value(keyOf("nodeName")).toString();
    h.bundleId = o.value(keyOf("bundleId")).toString();
    h.bundleSha256 = o.value(keyOf("bundleSha256")).toString();
    h.dbConfigVersion = readJsonI64(o, "dbConfigVersion", 0);
    h.publishedAtUtc = o.value(keyOf("publishedAtUtc")).toString();
    h.publisher = o.value(keyOf("publisher")).toString();
    h.note = o.value(keyOf("note")).toString();
    h.plane = o.value(keyOf("plane")).toInt(0);
    h.portCount = o.value(keyOf("portCount")).toInt(0);
    h.forwardCount = o.value(keyOf("forwardCount")).toInt(0);
    h.ownedAnalogCount = o.value(keyOf("ownedAnalogCount")).toInt(0);
    h.ownedDigitalCount = o.value(keyOf("ownedDigitalCount")).toInt(0);
    h.ownedPowerCount = o.value(keyOf("ownedPowerCount")).toInt(0);
    const QJsonArray aIds = o.value(keyOf("ownedAnalogIds")).toArray();
    h.ownedAnalogIds.reserve(static_cast<std::size_t>(aIds.size()));
    for (int i = 0; i < aIds.size(); ++i) {
        const std::int64_t id = aIds.at(i).toString().toLongLong();
        if (id > 0) {
            h.ownedAnalogIds.push_back(id);
        }
    }
    const QJsonArray dIds = o.value(keyOf("ownedDigitalIds")).toArray();
    h.ownedDigitalIds.reserve(static_cast<std::size_t>(dIds.size()));
    for (int i = 0; i < dIds.size(); ++i) {
        const std::int64_t id = dIds.at(i).toString().toLongLong();
        if (id > 0) {
            h.ownedDigitalIds.push_back(id);
        }
    }
    const QJsonArray pIds = o.value(keyOf("ownedPowerIds")).toArray();
    h.ownedPowerIds.reserve(static_cast<std::size_t>(pIds.size()));
    for (int i = 0; i < pIds.size(); ++i) {
        const std::int64_t id = pIds.at(i).toString().toLongLong();
        if (id > 0) {
            h.ownedPowerIds.push_back(id);
        }
    }
    const QJsonArray targets = o.value(keyOf("ownedTargets")).toArray();
    h.ownedTargets.reserve(static_cast<std::size_t>(targets.size()));
    for (int i = 0; i < targets.size(); ++i) {
        const QJsonArray pair = targets.at(i).toArray();
        if (pair.size() >= 2) {
            rtdb::ControlTargetKey k;
            k.targetKind = pair.at(0).toInt(0);
            k.targetId = pair.at(1).toString().toLongLong();
            h.ownedTargets.push_back(k);
        }
    }
    h.bootNonce = readJsonU64(o, "bootNonce", 0);
    *out = h;
    return true;
}

QByteArray encodeHelloAck(const HelloAckInfo& info)
{
    QJsonObject o;
    o.insert(keyOf("serverNodeName"), info.serverNodeName);
    o.insert(keyOf("serverRole"), info.serverRole);
    o.insert(keyOf("roleEpoch"), static_cast<double>(info.roleEpoch));
    o.insert(keyOf("accepted"), info.accepted);
    o.insert(keyOf("reason"), info.reason);
    o.insert(keyOf("serverBootNonce"), QString::number(info.serverBootNonce));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool decodeHelloAck(const QByteArray& payload, HelloAckInfo* out)
{
    if (out == nullptr) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject o = doc.object();
    out->serverNodeName = o.value(keyOf("serverNodeName")).toString();
    out->serverRole = o.value(keyOf("serverRole")).toInt(rtdb::NodeRoleUnknown);
    out->roleEpoch = static_cast<quint32>(o.value(keyOf("roleEpoch")).toDouble(0.0));
    out->accepted = o.value(keyOf("accepted")).toBool(true);
    out->reason = o.value(keyOf("reason")).toString();
    out->serverBootNonce = readJsonU64(o, "serverBootNonce", 0);
    return true;
}

QByteArray encodeHeartbeat(const HeartbeatInfo& info)
{
    QJsonObject o;
    o.insert(keyOf("utcMs"), QString::number(info.utcMs));
    o.insert(keyOf("role"), info.role);
    o.insert(keyOf("roleEpoch"), static_cast<double>(info.roleEpoch));
    o.insert(keyOf("dataBeatMs"), QString::number(info.dataBeatMs));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool decodeHeartbeat(const QByteArray& payload, HeartbeatInfo* out)
{
    if (out == nullptr) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject o = doc.object();
    out->utcMs = readJsonI64(o, "utcMs", 0);
    out->role = o.value(keyOf("role")).toInt(rtdb::NodeRoleUnknown);
    out->roleEpoch = static_cast<quint32>(o.value(keyOf("roleEpoch")).toDouble(0.0));
    out->dataBeatMs = readJsonI64(o, "dataBeatMs", 0);
    return true;
}

QByteArray encodeTelemetryBatch(const TelemetryBatch& batch)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    ds << static_cast<quint32>(batch.analogs.size());
    ds << static_cast<quint32>(batch.digitals.size());
    ds << static_cast<quint32>(batch.powers.size());
    ds << static_cast<quint32>(batch.soes.size());
    for (std::size_t i = 0; i < batch.analogs.size(); ++i) {
        const rtdb::AnalogValue& a = batch.analogs[i];
        ds << static_cast<qint64>(a.YCSIGNALID) << a.REALVALUE << static_cast<qint64>(a.STATUS)
           << static_cast<qint64>(a.CURRENTTIMETAG);
    }
    for (std::size_t i = 0; i < batch.digitals.size(); ++i) {
        const rtdb::DigitalValue& d = batch.digitals[i];
        ds << static_cast<qint64>(d.YXSIGNALID) << d.REALVALUE << static_cast<qint64>(d.STATUS)
           << static_cast<qint64>(d.CURRENTTIMETAG);
    }
    for (std::size_t i = 0; i < batch.powers.size(); ++i) {
        const rtdb::PowerValue& p = batch.powers[i];
        ds << static_cast<qint64>(p.YMSIGNALID) << p.REALVALUE << static_cast<qint64>(p.STATUS)
           << static_cast<qint64>(p.CURRENTTIMETAG);
    }
    for (std::size_t i = 0; i < batch.soes.size(); ++i) {
        const rtdb::SoeValue& s = batch.soes[i];
        ds << static_cast<qint64>(s.YXSIGNALID) << s.REALVALUE << static_cast<qint64>(s.STATUS)
           << static_cast<qint64>(s.CURRENTTIMETAG);
    }
    return ba;
}

bool decodeTelemetryBatch(const QByteArray& payload, TelemetryBatch* out)
{
    if (out == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    quint32 nYc = 0;
    quint32 nYx = 0;
    quint32 nYm = 0;
    quint32 nSoe = 0;
    ds >> nYc >> nYx >> nYm >> nSoe;
    if (ds.status() != QDataStream::Ok || nYc > 500000u || nYx > 500000u || nYm > 500000u
        || nSoe > 500000u) {
        return false;
    }
    const quint64 totalItems = static_cast<quint64>(nYc) + nYx + nYm + nSoe;
    if (payload.size() < 16 || static_cast<quint64>(payload.size() - 16) < totalItems * 32ULL) {
        return false;
    }
    TelemetryBatch b;
    b.analogs.reserve(nYc);
    for (quint32 i = 0; i < nYc; ++i) {
        qint64 id = 0;
        double val = 0.0;
        qint64 st = 0;
        qint64 ts = 0;
        ds >> id >> val >> st >> ts;
        if (ds.status() != QDataStream::Ok) return false;
        rtdb::AnalogValue a = rtdb::AnalogValue::empty();
        a.YCSIGNALID = id;
        a.REALVALUE = val;
        a.STATUS = st;
        a.CURRENTTIMETAG = ts;
        b.analogs.push_back(a);
    }
    b.digitals.reserve(nYx);
    for (quint32 i = 0; i < nYx; ++i) {
        qint64 id = 0;
        double val = 0.0;
        qint64 st = 0;
        qint64 ts = 0;
        ds >> id >> val >> st >> ts;
        if (ds.status() != QDataStream::Ok) return false;
        rtdb::DigitalValue d = rtdb::DigitalValue::empty();
        d.YXSIGNALID = id;
        d.REALVALUE = val;
        d.STATUS = st;
        d.CURRENTTIMETAG = ts;
        b.digitals.push_back(d);
    }
    b.powers.reserve(nYm);
    for (quint32 i = 0; i < nYm; ++i) {
        qint64 id = 0;
        double val = 0.0;
        qint64 st = 0;
        qint64 ts = 0;
        ds >> id >> val >> st >> ts;
        if (ds.status() != QDataStream::Ok) return false;
        rtdb::PowerValue p = rtdb::PowerValue::empty();
        p.YMSIGNALID = id;
        p.REALVALUE = val;
        p.STATUS = st;
        p.CURRENTTIMETAG = ts;
        b.powers.push_back(p);
    }
    b.soes.reserve(nSoe);
    for (quint32 i = 0; i < nSoe; ++i) {
        qint64 id = 0;
        double val = 0.0;
        qint64 st = 0;
        qint64 ts = 0;
        ds >> id >> val >> st >> ts;
        if (ds.status() != QDataStream::Ok) return false;
        rtdb::SoeValue s = rtdb::SoeValue::empty();
        s.YXSIGNALID = id;
        s.REALVALUE = val;
        s.STATUS = st;
        s.CURRENTTIMETAG = ts;
        b.soes.push_back(s);
    }
    *out = b;
    return true;
}

QByteArray encodeCommandValue(const rtdb::CommandValue& cmd)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    ds << static_cast<qint64>(cmd.CTRLSIGNALID) << static_cast<qint64>(cmd.CONTROLTYPE)
       << static_cast<qint64>(cmd.OPERTYPE) << cmd.SETTINGVALUE
       << static_cast<qint64>(cmd.controlStep) << static_cast<qint64>(cmd.wfResult)
       << static_cast<qint64>(cmd.wfRuleId);
    writeFixedChar(ds, cmd.operatorName, sizeof(cmd.operatorName));
    writeFixedChar(ds, cmd.supervisorName, sizeof(cmd.supervisorName));
    ds << static_cast<qint64>(cmd.ticketId) << static_cast<qint64>(cmd.ticketItem)
       << static_cast<qint64>(cmd.requestId) << static_cast<qint64>(cmd.source)
       << static_cast<qint64>(cmd.sourcePort) << static_cast<qint64>(cmd.sourceChannel);
    writeFixedChar(ds, cmd.sourceName, sizeof(cmd.sourceName));
    ds << static_cast<qint64>(cmd.CURRENTTIMETAG) << static_cast<qint64>(cmd.targetKind);
    writeFixedChar(ds, cmd.peerEndpoint, sizeof(cmd.peerEndpoint));
    writeRawBytes(ds, cmd.rawFrame, cmd.rawFrameLen, sizeof(cmd.rawFrame));
    return ba;
}

bool decodeCommandValue(const QByteArray& payload, rtdb::CommandValue* out)
{
    if (out == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    rtdb::CommandValue cmd = rtdb::CommandValue::empty();
    qint64 v0 = 0, v1 = 0, v2 = 0, v3 = 0, v4 = 0, v5 = 0;
    ds >> v0 >> v1 >> v2 >> cmd.SETTINGVALUE >> v3 >> v4 >> v5;
    cmd.CTRLSIGNALID = v0;
    cmd.CONTROLTYPE = v1;
    cmd.OPERTYPE = v2;
    cmd.controlStep = v3;
    cmd.wfResult = v4;
    cmd.wfRuleId = v5;
    readFixedChar(ds, cmd.operatorName, sizeof(cmd.operatorName));
    readFixedChar(ds, cmd.supervisorName, sizeof(cmd.supervisorName));
    qint64 t0 = 0, t1 = 0, t2 = 0, t3 = 0, t4 = 0, t5 = 0;
    ds >> t0 >> t1 >> t2 >> t3 >> t4 >> t5;
    cmd.ticketId = t0;
    cmd.ticketItem = t1;
    cmd.requestId = t2;
    cmd.source = t3;
    cmd.sourcePort = t4;
    cmd.sourceChannel = t5;
    readFixedChar(ds, cmd.sourceName, sizeof(cmd.sourceName));
    qint64 ts = 0, tk = 0;
    ds >> ts >> tk;
    cmd.CURRENTTIMETAG = ts;
    cmd.targetKind = tk;
    readFixedChar(ds, cmd.peerEndpoint, sizeof(cmd.peerEndpoint));
    cmd.rawFrameLen = readRawBytes(ds, cmd.rawFrame, sizeof(cmd.rawFrame));
    if (ds.status() != QDataStream::Ok) {
        return false;
    }
    *out = cmd;
    return true;
}

QByteArray encodeControlResult(const rtdb::ControlResult& res)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds << static_cast<qint64>(res.CTRLSIGNALID) << static_cast<qint64>(res.controlStep)
       << static_cast<qint64>(res.resultCode) << static_cast<qint64>(res.CURRENTTIMETAG)
       << static_cast<qint64>(res.source) << static_cast<qint64>(res.ticketId)
       << static_cast<qint64>(res.ticketItem);
    writeFixedChar(ds, res.reason, sizeof(res.reason));
    ds << static_cast<qint64>(res.requestId) << static_cast<qint64>(res.targetKind);
    writeFixedChar(ds, res.peerEndpoint, sizeof(res.peerEndpoint));
    writeRawBytes(ds, res.txFrame, res.txFrameLen, sizeof(res.txFrame));
    writeRawBytes(ds, res.rxFrame, res.rxFrameLen, sizeof(res.rxFrame));
    return ba;
}

bool decodeControlResult(const QByteArray& payload, rtdb::ControlResult* out)
{
    if (out == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    rtdb::ControlResult res = rtdb::ControlResult();
    qint64 a0 = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0, a5 = 0, a6 = 0;
    ds >> a0 >> a1 >> a2 >> a3 >> a4 >> a5 >> a6;
    res.CTRLSIGNALID = a0;
    res.controlStep = a1;
    res.resultCode = a2;
    res.CURRENTTIMETAG = a3;
    res.source = a4;
    res.ticketId = a5;
    res.ticketItem = a6;
    readFixedChar(ds, res.reason, sizeof(res.reason));
    qint64 reqId = 0, tk = 0;
    ds >> reqId >> tk;
    res.requestId = reqId;
    res.targetKind = tk;
    readFixedChar(ds, res.peerEndpoint, sizeof(res.peerEndpoint));
    res.txFrameLen = readRawBytes(ds, res.txFrame, sizeof(res.txFrame));
    res.rxFrameLen = readRawBytes(ds, res.rxFrame, sizeof(res.rxFrame));
    if (ds.status() != QDataStream::Ok) {
        return false;
    }
    *out = res;
    return true;
}

QByteArray encodeAutoSetpoints(const std::vector<rtdb::AutoSetpointRequest>& reqs)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    ds << static_cast<quint32>(reqs.size());
    for (std::size_t i = 0; i < reqs.size(); ++i) {
        const rtdb::AutoSetpointRequest& r = reqs[i];
        ds << static_cast<qint64>(r.targetKind) << static_cast<qint64>(r.targetId) << r.value
           << static_cast<qint32>(r.CONTROLTYPE) << static_cast<qint32>(r.objectId)
           << static_cast<quint64>(r.reqSeq) << static_cast<quint32>(r.issuerEpoch)
           << static_cast<quint16>(r.priority) << static_cast<quint16>(r.flags)
           << static_cast<qint64>(r.validUntilMonoMs);
    }
    return ba;
}

bool decodeAutoSetpoints(const QByteArray& payload, std::vector<rtdb::AutoSetpointRequest>* out)
{
    if (out == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    quint32 count = 0;
    ds >> count;
    if (ds.status() != QDataStream::Ok || count > 100000u || payload.size() < 4
        || static_cast<quint64>(payload.size() - 4) < static_cast<quint64>(count) * 52ULL) {
        return false;
    }
    std::vector<rtdb::AutoSetpointRequest> list;
    list.reserve(count);
    for (quint32 i = 0; i < count; ++i) {
        rtdb::AutoSetpointRequest r = rtdb::AutoSetpointRequest::empty();
        qint64 tk = 0, tid = 0, validUntil = 0;
        qint32 ct = 0, objId = 0;
        quint64 seq = 0;
        quint32 epoch = 0;
        quint16 pri = 0, flags = 0;
        ds >> tk >> tid >> r.value >> ct >> objId >> seq >> epoch >> pri >> flags >> validUntil;
        if (ds.status() != QDataStream::Ok) return false;
        r.targetKind = tk;
        r.targetId = tid;
        r.CONTROLTYPE = ct;
        r.objectId = objId;
        r.reqSeq = seq;
        r.issuerEpoch = epoch;
        r.priority = pri;
        r.flags = flags;
        r.validUntilMonoMs = validUntil;
        list.push_back(r);
    }
    *out = list;
    return true;
}

QByteArray encodeAutoSetpointAcks(const std::vector<AutoSetpointAckItem>& acks)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    ds << static_cast<quint32>(acks.size());
    for (std::size_t i = 0; i < acks.size(); ++i) {
        const AutoSetpointAckItem& item = acks[i];
        ds << static_cast<qint64>(item.targetKind) << static_cast<qint64>(item.targetId)
           << static_cast<quint64>(item.response.ackReqSeq)
           << static_cast<qint32>(item.response.state)
           << static_cast<qint64>(item.response.resultCode) << item.response.lastSentValue
           << static_cast<qint64>(item.response.ackMonoMs);
    }
    return ba;
}

bool decodeAutoSetpointAcks(const QByteArray& payload, std::vector<AutoSetpointAckItem>* out)
{
    if (out == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds.setFloatingPointPrecision(QDataStream::DoublePrecision);
    quint32 count = 0;
    ds >> count;
    if (ds.status() != QDataStream::Ok || count > 100000u || payload.size() < 4
        || static_cast<quint64>(payload.size() - 4) < static_cast<quint64>(count) * 52ULL) {
        return false;
    }
    std::vector<AutoSetpointAckItem> list;
    list.reserve(count);
    for (quint32 i = 0; i < count; ++i) {
        AutoSetpointAckItem item;
        qint64 tk = 0, tid = 0, rc = 0, ackMs = 0;
        quint64 ackSeq = 0;
        qint32 st = 0;
        ds >> tk >> tid >> ackSeq >> st >> rc >> item.response.lastSentValue >> ackMs;
        if (ds.status() != QDataStream::Ok) return false;
        item.targetKind = tk;
        item.targetId = tid;
        item.response.ackReqSeq = ackSeq;
        item.response.state = st;
        item.response.resultCode = rc;
        item.response.ackMonoMs = ackMs;
        list.push_back(item);
    }
    *out = list;
    return true;
}

QByteArray encodeDeployBundle(quint64 opId, const QByteArray& rawBundleBytes)
{
    QByteArray ba;
    QDataStream ds(&ba, QIODevice::WriteOnly);
    ds.setByteOrder(QDataStream::LittleEndian);
    ds << opId << rawBundleBytes;
    return ba;
}

bool decodeDeployBundle(const QByteArray& payload, quint64* opIdOut, QByteArray* rawBundleOut)
{
    if (opIdOut == nullptr || rawBundleOut == nullptr) {
        return false;
    }
    QDataStream ds(payload);
    ds.setByteOrder(QDataStream::LittleEndian);
    quint64 opId = 0;
    QByteArray raw;
    ds >> opId >> raw;
    if (ds.status() != QDataStream::Ok) {
        return false;
    }
    *opIdOut = opId;
    *rawBundleOut = raw;
    return true;
}

QByteArray encodeRollbackBundle(quint64 opId)
{
    QJsonObject o;
    o.insert(keyOf("opId"), QString::number(opId));
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool decodeRollbackBundle(const QByteArray& payload, quint64* opIdOut)
{
    if (opIdOut == nullptr) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) {
        return false;
    }
    *opIdOut = readJsonU64(doc.object(), "opId", 0);
    return true;
}

QByteArray encodeDeployAck(const DeployAckInfo& ack)
{
    QJsonObject o;
    o.insert(keyOf("opId"), QString::number(ack.opId));
    o.insert(keyOf("ok"), ack.ok);
    o.insert(keyOf("error"), ack.error);
    o.insert(keyOf("bundleId"), ack.bundleId);
    o.insert(keyOf("bundleSha256"), ack.bundleSha256);
    o.insert(keyOf("dbConfigVersion"), QString::number(ack.dbConfigVersion));
    o.insert(keyOf("publishedAtUtc"), ack.publishedAtUtc);
    return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

bool decodeDeployAck(const QByteArray& payload, DeployAckInfo* out)
{
    if (out == nullptr) {
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(payload);
    if (!doc.isObject()) {
        return false;
    }
    const QJsonObject o = doc.object();
    out->opId = readJsonU64(o, "opId", 0);
    out->ok = o.value(keyOf("ok")).toBool(false);
    out->error = o.value(keyOf("error")).toString();
    out->bundleId = o.value(keyOf("bundleId")).toString();
    out->bundleSha256 = o.value(keyOf("bundleSha256")).toString();
    out->dbConfigVersion = readJsonI64(o, "dbConfigVersion", 0);
    out->publishedAtUtc = o.value(keyOf("publishedAtUtc")).toString();
    return true;
}

}  // namespace fep
}  // namespace arp
