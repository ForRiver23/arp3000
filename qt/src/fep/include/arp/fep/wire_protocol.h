#ifndef ARP_FEP_WIRE_PROTOCOL_H
#define ARP_FEP_WIRE_PROTOCOL_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QByteArray>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

#include <vector>

namespace arp {
namespace fep {

const int kDefaultHubPortA = 29100;
const int kDefaultHubPortB = 29101;
const int kDefaultHeartbeatMs = 500;
const int kDefaultReconcileMs = 5000;
const int kDefaultScanMs = 50;
const quint32 kMaxWirePayloadBytes = 32u * 1024u * 1024u;

enum MessageType {
    MsgHello = 1,
    MsgHelloAck = 2,
    MsgHeartbeat = 3,
    MsgTelemetryBatch = 4,
    MsgCommandUp = 5,
    MsgControlDown = 6,
    MsgControlResultUp = 7,
    MsgControlResultDown = 8,
    MsgAutoSetpointDown = 9,
    MsgAutoSetpointAckUp = 10,
    MsgDeployBundle = 11,
    MsgRollbackBundle = 12,
    MsgDeployAck = 13
};

struct WireFrame {
    quint8 msgType;
    quint8 plane;  // 0 = A 网, 1 = B 网
    quint64 seq;
    qint64 nodeAliaId;
    QByteArray payload;

    WireFrame()
        : msgType(0)
        , plane(0)
        , seq(0)
        , nodeAliaId(0)
        , payload()
    {
    }
};

struct HelloInfo {
    qint64 nodeAliaId;
    QString nodeName;
    QString bundleId;
    QString bundleSha256;
    qint64 dbConfigVersion;
    QString publishedAtUtc;
    QString publisher;
    QString note;
    int plane;
    int portCount;
    int forwardCount;
    int ownedAnalogCount;
    int ownedDigitalCount;
    int ownedPowerCount;
    std::vector<std::int64_t> ownedAnalogIds;
    std::vector<std::int64_t> ownedDigitalIds;
    std::vector<std::int64_t> ownedPowerIds;
    std::vector<rtdb::ControlTargetKey> ownedTargets;
    quint64 bootNonce;

    HelloInfo()
        : nodeAliaId(0)
        , nodeName()
        , bundleId()
        , bundleSha256()
        , dbConfigVersion(0)
        , publishedAtUtc()
        , publisher()
        , note()
        , plane(0)
        , portCount(0)
        , forwardCount(0)
        , ownedAnalogCount(0)
        , ownedDigitalCount(0)
        , ownedPowerCount(0)
        , ownedAnalogIds()
        , ownedDigitalIds()
        , ownedPowerIds()
        , ownedTargets()
        , bootNonce(0)
    {
    }
};

struct HelloAckInfo {
    QString serverNodeName;
    int serverRole;
    quint32 roleEpoch;
    bool accepted;
    QString reason;
    quint64 serverBootNonce;

    HelloAckInfo()
        : serverNodeName()
        , serverRole(rtdb::NodeRoleUnknown)
        , roleEpoch(0)
        , accepted(true)
        , reason()
        , serverBootNonce(0)
    {
    }
};

struct HeartbeatInfo {
    qint64 utcMs;
    int role;
    quint32 roleEpoch;
    qint64 dataBeatMs;

    HeartbeatInfo()
        : utcMs(0)
        , role(rtdb::NodeRoleUnknown)
        , roleEpoch(0)
        , dataBeatMs(0)
    {
    }
};

struct TelemetryBatch {
    std::vector<rtdb::AnalogValue> analogs;
    std::vector<rtdb::DigitalValue> digitals;
    std::vector<rtdb::PowerValue> powers;
    std::vector<rtdb::SoeValue> soes;

    bool isEmpty() const
    {
        return analogs.empty() && digitals.empty() && powers.empty() && soes.empty();
    }
};

struct AutoSetpointAckItem {
    std::int64_t targetKind;
    std::int64_t targetId;
    rtdb::AutoSetpointResponse response;

    AutoSetpointAckItem()
        : targetKind(0)
        , targetId(0)
        , response(rtdb::AutoSetpointResponse::empty())
    {
    }
};

struct DeployAckInfo {
    quint64 opId;
    bool ok;
    QString error;
    QString bundleId;
    QString bundleSha256;
    qint64 dbConfigVersion;
    QString publishedAtUtc;

    DeployAckInfo()
        : opId(0)
        , ok(false)
        , error()
        , bundleId()
        , bundleSha256()
        , dbConfigVersion(0)
        , publishedAtUtc()
    {
    }
};

// 从环境变量 ARP_NETBUS_SECRET 读取可选共享认证密钥。
QByteArray envAuthSecret();

// 线格式打包与流式解包（可选 HMAC-SHA256 认证）。
QByteArray encodeFrame(const WireFrame& frame, const QByteArray& authSecret = QByteArray());
bool extractFrames(QByteArray* rxBuffer, const QByteArray& authSecret,
                   QVector<WireFrame>* outFrames, QString* error);

// 各消息载荷编解码。
QByteArray encodeHello(const HelloInfo& info);
bool decodeHello(const QByteArray& payload, HelloInfo* out);

QByteArray encodeHelloAck(const HelloAckInfo& info);
bool decodeHelloAck(const QByteArray& payload, HelloAckInfo* out);

QByteArray encodeHeartbeat(const HeartbeatInfo& info);
bool decodeHeartbeat(const QByteArray& payload, HeartbeatInfo* out);

QByteArray encodeTelemetryBatch(const TelemetryBatch& batch);
bool decodeTelemetryBatch(const QByteArray& payload, TelemetryBatch* out);

QByteArray encodeCommandValue(const rtdb::CommandValue& cmd);
bool decodeCommandValue(const QByteArray& payload, rtdb::CommandValue* out);

QByteArray encodeControlResult(const rtdb::ControlResult& res);
bool decodeControlResult(const QByteArray& payload, rtdb::ControlResult* out);

QByteArray encodeAutoSetpoints(const std::vector<rtdb::AutoSetpointRequest>& reqs);
bool decodeAutoSetpoints(const QByteArray& payload, std::vector<rtdb::AutoSetpointRequest>* out);

QByteArray encodeAutoSetpointAcks(const std::vector<AutoSetpointAckItem>& acks);
bool decodeAutoSetpointAcks(const QByteArray& payload, std::vector<AutoSetpointAckItem>* out);

QByteArray encodeDeployBundle(quint64 opId, const QByteArray& rawBundleBytes);
bool decodeDeployBundle(const QByteArray& payload, quint64* opIdOut, QByteArray* rawBundleOut);

QByteArray encodeRollbackBundle(quint64 opId);
bool decodeRollbackBundle(const QByteArray& payload, quint64* opIdOut);

QByteArray encodeDeployAck(const DeployAckInfo& ack);
bool decodeDeployAck(const QByteArray& payload, DeployAckInfo* out);

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_WIRE_PROTOCOL_H
