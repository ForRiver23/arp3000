#ifndef ARP_FEP_LINK_SERVICE_H
#define ARP_FEP_LINK_SERVICE_H

#include "arp/fep/link_status.h"
#include "arp/fep/wire_protocol.h"
#include "arp/front/fep_bundle.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QObject>
#include <QtCore/QPair>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QVector>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <QtNetwork/QTcpSocket>

#include <deque>
#include <memory>
#include <vector>

namespace arp {
namespace fep {

// 一台中心服务器（主或备）的 A/B 双网汇聚端点。
struct HubEndpoint {
    QString hostA;
    quint16 portA;
    QString hostB;
    quint16 portB;

    HubEndpoint() : hostA(), portA(kDefaultHubPortA), hostB(), portB(0) {}
};

struct LinkConfig {
    QString instanceName;
    bool attachRtdb;
    QString bundleDir;
    QString initialBundlePath;
    QVector<HubEndpoint> hubs;
    QString statusSocketName;
    QByteArray authSecret;
    int scanIntervalMs;
    int reconcileIntervalMs;
    int heartbeatIntervalMs;
    int reconnectIntervalMs;

    LinkConfig()
        : instanceName()
        , attachRtdb(true)
        , bundleDir()
        , initialBundlePath()
        , hubs()
        , statusSocketName()
        , authSecret()
        , scanIntervalMs(kDefaultScanMs)
        , reconcileIntervalMs(kDefaultReconcileMs)
        , heartbeatIntervalMs(kDefaultHeartbeatMs)
        , reconnectIntervalMs(500)
    {
    }
};

// 前置机侧无库双网桥接服务（arp_mod_fep_link 核心）：
//   - 前置机完全无数据库、无 SQLite，仅凭 FepBundleStore（active.arpfep / previous.arpfep）与本地实时库运行；
//   - 同时维持到主/备中心服务器 A/B 双网 TCP 长连接，上行报文同序号双发、下行报文按 seq 去重；
//   - 上行：消费本机实时库遥测/遥信/遥脉队列并按点号合并发送，断网期间无丢缓冲 SOE 并在恢复后全量对账，
//     转发调度下行命令（CommandUp）、装置控制回执（ControlResultUp）与自动遥调邮箱回执（AutoSetpointAckUp）；
//   - 下行：接收中心服务器遥控下行（ControlDown）、SCADA 结论（ControlResultDown）与自动遥调请求
//     （AutoSetpointDown，跨机 TTL 与 reqSeq 映射）；
//   - 远程配置包：响应中心显式下发（DeployBundle）与一键回滚（RollbackBundle），校验 SHA-256 原子落盘并
//     推进本机实时库配置版本戳，驱动本机 arp_mod_front 与 arp_fep_view 无重启热重载。
class LinkService : public QObject {
    Q_OBJECT

public:
    explicit LinkService(QObject* parent = nullptr);
    ~LinkService() override;

    bool start(const LinkConfig& config, QString* error, rtdb::RtdbMng* externalRtdb = nullptr);
    void stop();
    bool isRunning() const;

    const front::FepBundle& activeBundle() const;
    QString activeBundlePath() const;
    QString statusSocketName() const;
    LinkStatusSnapshot statusSnapshot() const;
    int connectedPlaneCount() const;
    bool hasActiveHub() const;

    // 主动触发一次全量断面扫描上送（自检或管理需要）。
    void triggerReconcile();

private slots:
    void onScanTick();
    void onReconcileTick();
    void onHeartbeatTick();
    void onReconnectTick();
    void onNewStatusConnection();

private:
    typedef QPair<qint64, qint64> TargetKeyPair;

    struct PlaneConn {
        int hubIndex;
        quint8 plane;
        QString host;
        quint16 port;
        QTcpSocket* socket;
        QByteArray rxBuffer;
        bool helloAcked;
        qint64 lastConnectAttemptMs;
        qint64 connectStartMonoMs;
        qint64 connectedMonoMs;
        qint64 lastRxMonoMs;

        PlaneConn()
            : hubIndex(-1)
            , plane(0)
            , host()
            , port(0)
            , socket(nullptr)
            , rxBuffer()
            , helloAcked(false)
            , lastConnectAttemptMs(0)
            , connectStartMonoMs(0)
            , connectedMonoMs(0)
            , lastRxMonoMs(0)
        {
        }
    };

    struct HubPeer {
        HubEndpoint endpoint;
        PlaneConn planeA;
        PlaneConn planeB;
        int serverRole;
        quint32 roleEpoch;
        quint64 serverBootNonce;
        qint64 lastRxUtcMs;
        quint64 rxFrames;
        quint64 txFrames;
        quint64 dedupDrops;
        QSet<quint64> seenSeqs;
        std::deque<quint64> seenOrder;

        HubPeer()
            : endpoint()
            , planeA()
            , planeB()
            , serverRole(rtdb::NodeRoleUnknown)
            , roleEpoch(0)
            , serverBootNonce(0)
            , lastRxUtcMs(0)
            , rxFrames(0)
            , txFrames(0)
            , dedupDrops(0)
            , seenSeqs()
            , seenOrder()
        {
        }
    };

    struct StatusConn {
        QLocalSocket* socket;
        QByteArray rxBuffer;

        StatusConn() : socket(nullptr), rxBuffer() {}
    };

    struct AutoTrackEntry {
        quint64 serverReqSeq;
        quint64 localReqSeq;
        quint64 lastAckedLocalSeq;
        qint32 lastAckedState;

        AutoTrackEntry()
            : serverReqSeq(0)
            , localReqSeq(0)
            , lastAckedLocalSeq(0)
            , lastAckedState(rtdb::AutoIdle)
        {
        }
    };

    void rebuildOwnedSets();
    void initHubPeers();
    void abortPlane(PlaneConn* planeConn);
    void checkPlaneTimeouts(qint64 nowMono);
    bool isPlaneWritable(const PlaneConn& planeConn) const;
    bool isHubWritable(const HubPeer* hub) const;
    bool hasHigherConnectedMaster(quint32 epoch) const;
    void connectPlane(PlaneConn* planeConn);
    void onPlaneConnected(PlaneConn* planeConn);
    void onPlaneReadyRead(PlaneConn* planeConn);
    void onPlaneDisconnected(PlaneConn* planeConn);
    void sendHelloOnPlane(PlaneConn* planeConn);
    void sendHelloAllConnected();
    void handleFrame(HubPeer* hub, PlaneConn* planeConn, const WireFrame& frame);
    bool recordAndCheckDuplicate(HubPeer* hub, quint64 seq);
    void syncServerRoleEpoch(HubPeer* sourceHub, int serverRole, quint32 roleEpoch,
                             bool fromHelloAck);
    HubPeer* pickActiveHub();
    bool sendToHub(HubPeer* hub, quint8 msgType, const QByteArray& payload);
    void pumpTelemetry(HubPeer* activeHub);
    void pumpCommandsAndResults(HubPeer* activeHub);
    void pumpAutoSetpointAcks(HubPeer* activeHub);
    bool sendFullReconcile(HubPeer* activeHub);
    void handleAutoSetpointDown(HubPeer* hub, const QByteArray& payload);
    void handleDeployBundle(HubPeer* hub, const QByteArray& payload);
    void handleRollbackBundle(HubPeer* hub, const QByteArray& payload);
    void publishLocalConfigStamp(qint64 dbConfigVersion);
    void onStatusReadyRead(QLocalSocket* socket);
    void onStatusDisconnected(QLocalSocket* socket);

    LinkConfig m_config;
    rtdb::RtdbMng* m_rtdb;
    bool m_ownsRtdbAttach;
    bool m_running;
    std::unique_ptr<front::FepBundleStore> m_store;
    front::FepBundle m_bundle;
    std::vector<std::int64_t> m_ownedAnalogIds;
    std::vector<std::int64_t> m_ownedDigitalIds;
    std::vector<std::int64_t> m_ownedPowerIds;
    std::vector<rtdb::ControlTargetKey> m_ownedTargets;
    QVector<HubPeer*> m_hubs;
    QMap<TargetKeyPair, AutoTrackEntry> m_autoTracked;
    QLocalServer m_statusServer;
    QHash<QLocalSocket*, StatusConn*> m_statusConns;
    qint64 m_lastDeployUtcMs;
    QString m_lastDeploySummary;
    quint64 m_bootNonce;
    quint64 m_nextTxSeq;
    quint32 m_lastLocalRoleEpoch;
    std::uint64_t m_lastOverflowGen;
    bool m_forceReconcile;
    HubPeer* m_lastActiveHub;
    std::deque<rtdb::SoeValue> m_pendingSoes;
    std::deque<rtdb::CommandValue> m_pendingCommandsUp;
    std::deque<rtdb::ControlResult> m_pendingResultsUp;
    QTimer m_scanTimer;
    QTimer m_reconcileTimer;
    QTimer m_heartbeatTimer;
    QTimer m_reconnectTimer;
};

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_LINK_SERVICE_H
