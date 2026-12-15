#ifndef ARP_FEP_HUB_SERVICE_H
#define ARP_FEP_HUB_SERVICE_H

#include "arp/fep/hub_control.h"
#include "arp/fep/wire_protocol.h"
#include "arp/front/rtdb_sink.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QtCore/QByteArray>
#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QObject>
#include <QtCore/QPair>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtNetwork/QLocalServer>
#include <QtNetwork/QLocalSocket>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>

#include <deque>
#include <memory>
#include <vector>

namespace arp {
namespace fep {

struct HubConfig {
    QString instanceName;
    bool attachRtdb;
    QString serverNodeName;
    QString listenAddressA;
    quint16 portA;
    bool enablePlaneB;
    QString listenAddressB;
    quint16 portB;
    QString controlSocketName;
    QByteArray authSecret;
    int pumpIntervalMs;
    int heartbeatIntervalMs;
    int deployTimeoutMs;

    HubConfig()
        : instanceName()
        , attachRtdb(true)
        , serverNodeName()
        , listenAddressA()
        , portA(kDefaultHubPortA)
        , enablePlaneB(true)
        , listenAddressB()
        , portB(kDefaultHubPortB)
        , controlSocketName()
        , authSecret()
        , pumpIntervalMs(20)
        , heartbeatIntervalMs(kDefaultHeartbeatMs)
        , deployTimeoutMs(12000)
    {
    }
};

// 中心服务器侧多前置双网汇聚服务（arp_mod_fep_hub 核心）：
//   - 同时监听 A/B 双网 TCP 端口，支持多台前置节点接入并按报文序号 seq 自动去重；
//   - 上行：将前置遥测/遥信/遥脉/SOE 经 RtdbSink 写入中心实时库（自动维护 rawFieldValue/rawFieldMonoMs
//     与 SOE 无丢队列），转发调度遥控/遥调命令与装置控制回执（完整保留布局 19 对端地址与原始报文）；
//   - 下行：按各前置上报的 ownedTargets 精确过滤分发 Lane M 遥控下行与 Lane A 自动遥调邮箱，并将
//     SCADA 结论按 requestId 回传发起前置；
//   - 配置管理：仅响应本机 QLocalServer 显式人工下发/回滚/状态查询，绝不监听 RTMODIFYONLINE 自动推送。
class HubService : public QObject {
    Q_OBJECT

public:
    explicit HubService(QObject* parent = nullptr);
    ~HubService() override;

    bool start(const HubConfig& config, QString* error, rtdb::RtdbMng* externalRtdb = nullptr);
    void stop();
    bool isRunning() const;

    quint16 listenPortA() const;
    quint16 listenPortB() const;
    QString controlSocketName() const;
    HubStatusSnapshot statusSnapshot() const;

private slots:
    void onNewConnectionA();
    void onNewConnectionB();
    void onNewControlConnection();
    void onPumpTick();
    void onHeartbeatTick();

private:
    typedef QPair<qint64, qint64> TargetKeyPair;

    struct TcpConn {
        QTcpSocket* socket;
        quint8 plane;
        qint64 nodeAliaId;
        quint64 bootNonce;
        bool helloDone;
        qint64 connectedMonoMs;
        qint64 lastRxMonoMs;
        QByteArray rxBuffer;

        TcpConn()
            : socket(nullptr)
            , plane(0)
            , nodeAliaId(0)
            , bootNonce(0)
            , helloDone(false)
            , connectedMonoMs(0)
            , lastRxMonoMs(0)
            , rxBuffer()
        {
        }
    };

    struct PeerSession {
        qint64 nodeAliaId;
        quint64 bootNonce;
        HelloInfo info;
        QTcpSocket* socketA;
        QTcpSocket* socketB;
        QString peerAddressA;
        QString peerAddressB;
        qint64 lastRxUtcMs;
        quint64 rxFrames;
        quint64 txFrames;
        quint64 dedupDrops;
        quint64 nextTxSeq;
        bool needsAutoResync;
        bool pointsInvalidated;
        QSet<std::int64_t> ownedAnalogIds;
        QSet<std::int64_t> ownedDigitalIds;
        QSet<std::int64_t> ownedPowerIds;
        std::vector<rtdb::ControlTargetKey> sortedTargets;
        QSet<TargetKeyPair> targetSet;
        QMap<TargetKeyPair, quint64> lastSentAutoReqSeq;
        std::deque<rtdb::CommandValue> pendingControlDown;
        QSet<quint64> seenSeqs;
        std::deque<quint64> seenOrder;

        PeerSession()
            : nodeAliaId(0)
            , bootNonce(0)
            , info()
            , socketA(nullptr)
            , socketB(nullptr)
            , peerAddressA()
            , peerAddressB()
            , lastRxUtcMs(0)
            , rxFrames(0)
            , txFrames(0)
            , dedupDrops(0)
            , nextTxSeq(1)
            , needsAutoResync(true)
            , pointsInvalidated(false)
            , ownedAnalogIds()
            , ownedDigitalIds()
            , ownedPowerIds()
            , sortedTargets()
            , targetSet()
            , lastSentAutoReqSeq()
            , pendingControlDown()
            , seenSeqs()
            , seenOrder()
        {
        }
    };

    struct ControlConn {
        QLocalSocket* socket;
        QByteArray rxBuffer;

        ControlConn() : socket(nullptr), rxBuffer() {}
    };

    struct PendingDeploy {
        quint64 opId;
        qint64 nodeAliaId;
        QPointer<QLocalSocket> clientSocket;
        QTimer* timeoutTimer;

        PendingDeploy() : opId(0), nodeAliaId(0), clientSocket(nullptr), timeoutTimer(nullptr) {}
    };

    struct CommandOrigin {
        qint64 nodeAliaId;
        qint64 utcMs;

        CommandOrigin() : nodeAliaId(0), utcMs(0) {}
    };

    void acceptTcpClient(QTcpServer* server, quint8 plane);
    void onTcpReadyRead(QTcpSocket* socket);
    void onTcpDisconnected(QTcpSocket* socket);
    void handleFrame(TcpConn* conn, const WireFrame& frame);
    void handleHello(TcpConn* conn, const WireFrame& frame);
    bool recordAndCheckDuplicate(PeerSession* peer, quint64 seq);
    bool isSocketWritable(const QTcpSocket* socket) const;
    bool isPeerWritable(const PeerSession* peer) const;
    bool sendFrameToSocket(QTcpSocket* socket, const WireFrame& frame, PeerSession* peer);
    bool sendToPeer(PeerSession* peer, quint8 msgType, const QByteArray& payload);
    bool isServerActive() const;
    void pumpControlDown();
    void pumpScadaResults();
    void pumpAutoSetpoints();
    bool ownedByOtherOnlinePeer(const PeerSession* self, int kind, std::int64_t id) const;
    void invalidateRemovedPoints(const PeerSession* peer,
                                 const QSet<std::int64_t>& nextAnalogs,
                                 const QSet<std::int64_t>& nextDigitals,
                                 const QSet<std::int64_t>& nextPowers);
    void invalidatePeerPoints(PeerSession* peer);
    void pruneCommandOrigins(qint64 nowMs);

    void onControlReadyRead(QLocalSocket* socket);
    void onControlDisconnected(QLocalSocket* socket);
    void handleControlPacket(QLocalSocket* socket, const QJsonObject& req);
    void finishPendingDeploy(quint64 opId, const HubDeployResult& result);

    HubConfig m_config;
    rtdb::RtdbMng* m_rtdb;
    bool m_ownsRtdbAttach;
    std::unique_ptr<front::RtdbSink> m_sink;
    bool m_running;
    QTcpServer m_serverA;
    QTcpServer m_serverB;
    QLocalServer m_controlServer;
    QTimer m_pumpTimer;
    QTimer m_heartbeatTimer;
    QHash<QTcpSocket*, TcpConn*> m_tcpConns;
    QMap<qint64, PeerSession*> m_peers;
    QHash<QLocalSocket*, ControlConn*> m_controlConns;
    QHash<quint64, PendingDeploy*> m_pendingDeploys;
    QHash<qint64, CommandOrigin> m_commandOrigins;
    rtdb::QueueCursor m_scadaResultCursor;
    std::uint32_t m_lastAutoSeq;
    quint64 m_nextDeployOpId;
    quint64 m_serverBootNonce;
};

}  // namespace fep
}  // namespace arp

#endif  // ARP_FEP_HUB_SERVICE_H
