#ifndef ARP_FEP_LINK_STATUS_H
#define ARP_FEP_LINK_STATUS_H

#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QByteArray>
#include <QtCore/QJsonObject>
#include <QtCore/QObject>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QVector>
#include <QtGlobal>

class QLocalSocket;

namespace arp {
namespace fep {

// 前置机桥接服务（arp_mod_fep_link）的本机只读状态查询通道名。
// 供前置无库监视界面（arp_fep_view）与自检查询本机到主/备中心服务器的 A/B 双网链路状态。
QString linkStatusName(const QString& instanceName);

// 前置机到单台中心服务器（主或备）的 A/B 双网链路状态。
struct LinkHubStatus {
    QString hostA;
    quint16 portA;
    bool planeAUp;
    QString hostB;
    quint16 portB;
    bool planeBUp;
    int serverRole;
    quint32 roleEpoch;
    bool isActive;
    qint64 lastRxUtcMs;
    quint64 rxFrames;
    quint64 txFrames;
    quint64 dedupDrops;

    LinkHubStatus()
        : hostA()
        , portA(0)
        , planeAUp(false)
        , hostB()
        , portB(0)
        , planeBUp(false)
        , serverRole(rtdb::NodeRoleUnknown)
        , roleEpoch(0)
        , isActive(false)
        , lastRxUtcMs(0)
        , rxFrames(0)
        , txFrames(0)
        , dedupDrops(0)
    {
    }
};

// 前置机桥接服务只读运行快照。
struct LinkStatusSnapshot {
    QString instanceName;
    qint64 nodeAliaId;
    QString nodeName;
    QString bundleId;
    QString bundleSha256;
    qint64 dbConfigVersion;
    bool hasPreviousBundle;
    int pendingSoeCount;
    quint64 rxTotalFrames;
    quint64 txTotalFrames;
    quint64 dedupTotalDrops;
    qint64 lastDeployUtcMs;
    QString lastDeploySummary;
    QVector<LinkHubStatus> hubs;

    LinkStatusSnapshot()
        : instanceName()
        , nodeAliaId(0)
        , nodeName()
        , bundleId()
        , bundleSha256()
        , dbConfigVersion(0)
        , hasPreviousBundle(false)
        , pendingSoeCount(0)
        , rxTotalFrames(0)
        , txTotalFrames(0)
        , dedupTotalDrops(0)
        , lastDeployUtcMs(0)
        , lastDeploySummary()
        , hubs()
    {
    }
};

QJsonObject linkStatusToJson(const LinkStatusSnapshot& snapshot);
bool linkStatusFromJson(const QJsonObject& obj, LinkStatusSnapshot* out);

// 同步查询客户端（供命令行或自检程序使用）。
class LinkStatusClient {
public:
    explicit LinkStatusClient(const QString& socketName);

    QString socketName() const;
    bool requestStatus(LinkStatusSnapshot* out, QString* error, int timeoutMs = 3000) const;

private:
    QString m_socketName;
};

// 异步非阻塞状态轮询器（供 arp_fep_view 主界面线程使用，避免桥接未启动时阻塞界面事件循环）。
class LinkStatusWatcher : public QObject {
    Q_OBJECT

public:
    explicit LinkStatusWatcher(QObject* parent = nullptr);
    ~LinkStatusWatcher() override;

    void setSocketName(const QString& socketName);
    QString socketName() const;
    void requestRefresh();

signals:
    void statusUpdated(const arp::fep::LinkStatusSnapshot& snapshot);
    void statusUnavailable(const QString& reason);

private slots:
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onTimeout();

private:
    void finishRequest();

    QString m_socketName;
    QLocalSocket* m_socket;
    QByteArray m_rxBuffer;
    QTimer m_timeoutTimer;
    bool m_inFlight;
    bool m_delivered;
};

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_LINK_STATUS_H
