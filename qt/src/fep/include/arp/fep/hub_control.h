#ifndef ARP_FEP_HUB_CONTROL_H
#define ARP_FEP_HUB_CONTROL_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QString>
#include <QtCore/QVector>
#include <QtGlobal>

namespace arp {
namespace fep {

// 中心服务器前置汇聚服务（arp_mod_fep_hub）的本机管理套接字名称。
// 由 arp_fep_deploy（及 arp_studio 下发对话框）连接，用于人工查询在线前置、显式下发配置包与回滚。
QString hubControlName(const QString& instanceName);

// 单台前置节点在中心汇聚服务侧的运行摘要。
struct FepPeerStatus {
    qint64 nodeAliaId;
    QString nodeName;
    bool planeAUp;
    bool planeBUp;
    QString peerAddressA;
    QString peerAddressB;
    QString bundleId;
    QString bundleSha256;
    qint64 dbConfigVersion;
    QString publishedAtUtc;
    QString publisher;
    QString note;
    int portCount;
    int forwardCount;
    int ownedAnalogCount;
    int ownedDigitalCount;
    int ownedPowerCount;
    int ownedTargetCount;
    qint64 lastRxUtcMs;
    quint64 rxFrames;
    quint64 txFrames;
    quint64 dedupDrops;

    FepPeerStatus()
        : nodeAliaId(0)
        , nodeName()
        , planeAUp(false)
        , planeBUp(false)
        , peerAddressA()
        , peerAddressB()
        , bundleId()
        , bundleSha256()
        , dbConfigVersion(0)
        , publishedAtUtc()
        , publisher()
        , note()
        , portCount(0)
        , forwardCount(0)
        , ownedAnalogCount(0)
        , ownedDigitalCount(0)
        , ownedPowerCount(0)
        , ownedTargetCount(0)
        , lastRxUtcMs(0)
        , rxFrames(0)
        , txFrames(0)
        , dedupDrops(0)
    {
    }
};

// 中心汇聚服务状态快照。
struct HubStatusSnapshot {
    QString serverNodeName;
    int serverRole;
    quint32 roleEpoch;
    quint16 listenPortA;
    quint16 listenPortB;
    QVector<FepPeerStatus> peers;

    HubStatusSnapshot()
        : serverNodeName()
        , serverRole(rtdb::NodeRoleUnknown)
        , roleEpoch(0)
        , listenPortA(0)
        , listenPortB(0)
        , peers()
    {
    }
};

// 显式下发或回滚前置配置包的回执。
struct HubDeployResult {
    bool ok;
    QString error;
    qint64 nodeAliaId;
    QString bundleId;
    QString bundleSha256;
    qint64 dbConfigVersion;
    QString publishedAtUtc;

    HubDeployResult()
        : ok(false)
        , error()
        , nodeAliaId(0)
        , bundleId()
        , bundleSha256()
        , dbConfigVersion(0)
        , publishedAtUtc()
    {
    }
};

// 本机管理 IPC 分帧：4 字节大端长度 + UTF-8 压缩 JSON 对象。
QByteArray encodeLocalPacket(const QJsonObject& obj);
bool extractLocalPackets(QByteArray* rxBuffer, QVector<QJsonObject>* outPackets, QString* error);

QJsonObject statusToJson(const HubStatusSnapshot& snapshot);
bool statusFromJson(const QJsonObject& obj, HubStatusSnapshot* out);

QJsonObject deployResultToJson(const HubDeployResult& result);
bool deployResultFromJson(const QJsonObject& obj, HubDeployResult* out);

// 本机管理客户端（供 arp_fep_deploy CLI 与自检使用）。
class HubControlClient {
public:
    explicit HubControlClient(const QString& controlName);

    QString controlName() const;

    bool requestStatus(HubStatusSnapshot* out, QString* error, int timeoutMs = 5000) const;
    bool pushBundle(qint64 nodeAliaId, const QByteArray& rawBundleBytes, HubDeployResult* out,
                    QString* error, int timeoutMs = 15000) const;
    bool rollbackBundle(qint64 nodeAliaId, HubDeployResult* out, QString* error,
                        int timeoutMs = 15000) const;

private:
    bool roundTrip(const QJsonObject& request, QJsonObject* response, QString* error,
                   int timeoutMs) const;

    QString m_controlName;
};

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_HUB_CONTROL_H
