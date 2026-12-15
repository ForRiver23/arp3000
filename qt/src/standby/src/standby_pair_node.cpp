#include "standby_pair_node.h"

#include "modify_log_store.h"
#include "node_config.h"

#include "arp/db/database.h"
#include "arp/dbsync/sync_engine.h"
#include "arp/operate/config_watch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkInterface>
#include <QNetworkProxy>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStringList>
#include <QTcpSocket>
#include <QThread>
#include <QWaitCondition>

#include <algorithm>
#include <csignal>
#include <cstdio>
#include <vector>

namespace arp {
namespace standby {
namespace {

const char kHeartbeatTag[] = "HB";
const qint64 kHeartbeatPeriodMs = 200;
const qint64 kDefaultStartWaitMs = 2000;
const qint64 kCardPollPeriodMs = 1000;
const qint64 kWitnessHealthyPollMs = 500;
const qint64 kWitnessUnhealthyPollMs = 250;
const int kWitnessConnectTimeoutMs = 400;
const int kHeartbeatTimeoutMs = 1000;
// 附着 arp_rtdbmng 建的段时最多等这么久。
const qint64 kAttachWaitMs = 20000;
// 同步计数在状态文件里至少每秒刷新一次，自检据此算带宽。
const qint64 kStatusPeriodMs = 1000;
// 改库同步判角色时两条记录的 NODEID，只在本节点内区分本机与对端。
const qint64 kModifyLocalNodeId = 1;
const qint64 kModifyPeerNodeId = 2;
const int kMaxWorkerEventInbox = 512;
const int kMaxRetiredPeerNonces = 8;
const qint64 kConfigFallbackPollMs = 250;
const qint64 kConfigOpenRetryMs = 1000;

RtNodeInfo makeNode(int prop, const QString &name, int card1, int card2, bool dualNet)
{
    RtNodeInfo node;
    node.hostSlaveProp = prop;
    node.mainSlaveStatus = NumberField::of(MainSlaveStatusUnknown);
    node.nodeStatus = NumberField::of(NodeStatusOnline);
    node.card1Status = NumberField::of(card1);
    node.card2Status = NumberField::of(card2);
    node.bDoubleNet = NumberField::of(dualNet ? DoubleNetDual : DoubleNetSingle);
    node.doubleMainOrMainSlave = NumberField::of(RedundancyMainSlave);
    node.nodeName = name;
    node.nodeIp1 = QStringLiteral("token-1");
    node.nodeIp2 = dualNet ? QStringLiteral("token-2") : QString();
    return node;
}

RtUnitInfo makeUnit(int mainInsect, int slaveInsect, bool dualNet)
{
    RtUnitInfo unit;
    unit.doubleNet = NumberField::of(dualNet ? DoubleNetDual : DoubleNetSingle);
    unit.ipA = QStringLiteral("token-ipa");
    unit.ipB = dualNet ? QStringLiteral("token-ipb") : QString();
    unit.portA = NumberField::of(4001);
    unit.portB = NumberField::of(4002);
    unit.aChannelUsingYxId = NumberField::of(9101);
    unit.bChannelUsingYxId = NumberField::of(9102);
    unit.mainPortInsectId = NumberField::of(mainInsect);
    unit.slavePortInsectId = NumberField::of(slaveInsect);
    return unit;
}

CfgCommPort makePort(int portInsect, int slaveInsect, bool dualNet)
{
    CfgCommPort port;
    port.mainSlave = NumberField::of(CommMainSlaveMain);
    port.portInsectId = portInsect;
    port.slavePortInsectId = NumberField::of(slaveInsect);
    port.boundNet = NumberField::of(dualNet ? BoundNetUnbound : BoundNetA);
    port.paraNetAddr = QStringLiteral("token-pa");
    port.paraNetAddrB = dualNet ? QStringLiteral("token-pb") : QString();
    return port;
}

SysInfoTable dualSys(const QString &masterName, bool dualNet)
{
    SysInfoTable sys;
    sys.serverMode = ServerModeDual;
    sys.fronterMode = NumberField::of(FronterModeSingle);
    sys.netMode = NumberField::of(dualNet ? NetModeDual : NetModeSingle);
    sys.defaultMainServer = masterName;
    sys.aNetYxId = NumberField::of(8101);
    sys.bNetYxId = NumberField::of(8102);
    return sys;
}

bool needsInterfaceCheck(const QString &addressText)
{
    const QString trimmed = addressText.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QHostAddress address;
    if (!address.setAddress(trimmed)) {
        return true;
    }
    return !address.isLoopback();
}

bool interfaceOnline(const QList<QNetworkInterface> &interfaces, const QString &addressText)
{
    const QString trimmed = addressText.trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }
    QHostAddress target;
    if (!target.setAddress(trimmed)) {
        return false;
    }
    if (target.isLoopback()) {
        return true;
    }
    const QNetworkInterface::InterfaceFlags required
        = QNetworkInterface::IsUp | QNetworkInterface::IsRunning;
    for (int i = 0; i < interfaces.size(); ++i) {
        const QNetworkInterface &iface = interfaces.at(i);
        if ((iface.flags() & required) != required) {
            continue;
        }
        const QList<QNetworkAddressEntry> entries = iface.addressEntries();
        for (int j = 0; j < entries.size(); ++j) {
            if (entries.at(j).ip().isEqual(target, QHostAddress::ConvertV4MappedToIPv4)) {
                return true;
            }
        }
    }
    return false;
}

bool parseHostPort(const QString &text, QString *host, quint16 *port)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    QString hostPart;
    QString portPart;
    if (trimmed.startsWith(QLatin1Char('['))) {
        const int close = trimmed.indexOf(QLatin1String("]:"));
        if (close <= 1) {
            return false;
        }
        hostPart = trimmed.mid(1, close - 1).trimmed();
        portPart = trimmed.mid(close + 2).trimmed();
    } else {
        const int colon = trimmed.lastIndexOf(QLatin1Char(':'));
        if (colon <= 0) {
            return false;
        }
        hostPart = trimmed.left(colon).trimmed();
        portPart = trimmed.mid(colon + 1).trimmed();
    }
    bool ok = false;
    const int p = portPart.toInt(&ok);
    if (!ok || p <= 0 || p > 65535 || hostPart.isEmpty()) {
        return false;
    }
    *host = hostPart;
    *port = static_cast<quint16>(p);
    return true;
}

bool probeTcpEndpoint(const QString &endpoint)
{
    QString host;
    quint16 port = 0;
    if (!parseHostPort(endpoint, &host, &port)) {
        return false;
    }
    QTcpSocket socket;
    socket.setProxy(QNetworkProxy::NoProxy);
    socket.connectToHost(host, port);
    const bool connected = socket.waitForConnected(kWitnessConnectTimeoutMs);
    socket.abort();
    return connected;
}

void appendWitnessList(const QString &raw, QStringList *out)
{
    const QStringList parts = raw.split(QLatin1Char(','));
    for (int i = 0; i < parts.size(); ++i) {
        const QString item = parts.at(i).trimmed();
        if (!item.isEmpty()) {
            out->append(item);
        }
    }
}

// 产品程序收到 SIGTERM、SIGINT、Windows 的 SIGBREAK（arp_launcher 停进程、控制台 Ctrl+C）时置位，
// 主循环看到后正常收尾。
volatile std::sig_atomic_t g_stopSignal = 0;

void onStopSignal(int) { g_stopSignal = 1; }

/* 一个平面的地址：没给地址时用本机回环（自检在一台机器上起两个节点）。 */
netbus::PlaneAddress planeAddress(const QString &localAddress, int localPort,
                                  const QString &peerAddress, int peerPort)
{
    const QString loopback = QHostAddress(QHostAddress::LocalHost).toString();
    netbus::PlaneAddress address;
    address.configured = true;
    address.localAddress = localAddress.isEmpty() ? loopback : localAddress;
    address.localPort = localPort;
    address.peerAddress = peerAddress.isEmpty() ? loopback : peerAddress;
    address.peerPort = peerPort;
    return address;
}

std::vector<qint64> sequentialIds(int points)
{
    std::vector<qint64> ids;
    for (int i = 1; i <= points; ++i) {
        ids.push_back(i);
    }
    return ids;
}

rtdb::Capacity nodeCapacity(int points)
{
    rtdb::Capacity capacity;
    capacity.analogPoints = points + 16;
    capacity.digitalPoints = points + 16;
    capacity.powerPoints = points + 16;
    capacity.ycQueue = 64;
    capacity.yxQueue = 64;
    capacity.soeQueue = 16;
    capacity.commandQueue = 32;
    capacity.controlResultQueue = 8;
    capacity.controlDownQueue = 8;
    capacity.ackQueue = 8;
    return capacity;
}

}  // namespace

// 主线程与后台工作线程共享的改库内存态同步控制块：
// - 唯一一份 ModifyServer 由 StandbyPairNode 持有，消除主/工双份服务器各自用严格 `>` 比较导致并发 v+1 双向丢弃的问题；
// - mutex 仅在内存操作期间短暂持有，严禁在持锁期间执行阻塞数据库 I/O，也严禁与 AsyncWorker::m_mutex 嵌套加锁。
struct StandbyPairNode::ModifySharedState {
    QMutex mutex;
    dbmodify::ModifyServer *server;
    quint64 stateRevision;
    quint64 resetGeneration;
    qint64 persistedVersion;
    quint64 persistedResetGeneration;
    bool needsFullDbRewrite;
    bool storeReady;
    bool forceImmediateDbPoll;
    quint64 dbPollGeneration;

    ModifySharedState(dbmodify::ModifyServer *srv, bool ready)
        : mutex()
        , server(srv)
        , stateRevision(0)
        , resetGeneration(0)
        , persistedVersion(0)
        , persistedResetGeneration(0)
        , needsFullDbRewrite(false)
        , storeReady(ready)
        , forceImmediateDbPoll(false)
        , dbPollGeneration(0)
    {
    }
};

// 后台工作线程：把全部阻塞数据库 I/O（RTNODEINFO 写回、在线改库落库、事件复制）、
// 系统网卡状态查询和外部见证 TCP 探测与 20 ms 心跳/状态机主循环彻底解耦。
// 全部 arp::db::Database 连接只在 run() 线程内创建、打开、读写与关闭，避免跨线程访问驱动连接。
class StandbyPairNode::AsyncWorker : public QThread {
public:
    struct Snapshot {
        bool nicUpA = true;
        bool nicUpB = true;
        bool witnessReachable = true;
        bool modifyStoreEnabled = false;
        bool modifyStoreReady = true;
        qint64 modifyLoadedVersion = 0;
        qint64 modifyPersistedVersion = 0;
        int modifyStoreWrites = 0;
        int modifyStoreRuntimeLoads = 0;
        int modifyStoreFailures = 0;
        qint64 modifyStoreLastFlushUs = 0;
        QString modifyStoreError;
        int nodeInfoWrites = 0;
        int nodeInfoFailures = 0;
        EventSyncStats eventStats;
        SignSyncStats signStats;
        quint64 pointTablesRevision = 0;
        bool pointTablesUpdated = false;
        std::vector<qint64> analogIds;
        std::vector<qint64> digitalIds;
        std::vector<qint64> powerIds;
    };

    AsyncWorker(const PairNodeOptions &options, netbus::NetBus *bus,
                ModifySharedState *modifyShared)
        : m_options(options)
        , m_bus(bus)
        , m_modifyShared(modifyShared)
        , m_stop(false)
        , m_hasNodeInfo(false)
        , m_rolesResolved(false)
        , m_localPrimary(false)
        , m_modifyDirty(false)
        , m_nicUpA(true)
        , m_nicUpB(options.planeB)
        , m_witnessReachable(options.witnessEndpoints.isEmpty())
        , m_modifyStoreEnabled(!options.dbConfig.isEmpty())
        , m_modifyStoreReady(options.dbConfig.isEmpty())
        , m_modifyLoadedVersion(0)
        , m_modifyPersistedVersion(0)
        , m_modifyStoreWrites(0)
        , m_modifyStoreRuntimeLoads(0)
        , m_modifyStoreFailures(0)
        , m_modifyStoreLastFlushUs(0)
        , m_nodeInfoWrites(0)
        , m_nodeInfoFailures(0)
        , m_pointTablesRevision(0)
        , m_analogIds(options.analogIds)
        , m_digitalIds(options.digitalIds)
        , m_powerIds(options.powerIds)
    {
    }

    void requestStop()
    {
        QMutexLocker locker(&m_mutex);
        m_stop = true;
        m_wake.wakeAll();
    }

    void setNodeInfo(const NodeInfoState &local, const NodeInfoState &peer)
    {
        QMutexLocker locker(&m_mutex);
        const bool changed = !m_hasNodeInfo || !(m_desiredLocal == local)
                             || !(m_desiredPeer == peer);
        m_hasNodeInfo = true;
        m_desiredLocal = local;
        m_desiredPeer = peer;
        if (changed) {
            m_wake.wakeOne();
        }
    }

    void setRolesResolved(bool resolved, bool localPrimary)
    {
        QMutexLocker locker(&m_mutex);
        if (m_rolesResolved != resolved || m_localPrimary != localPrimary) {
            m_rolesResolved = resolved;
            m_localPrimary = localPrimary;
            m_wake.wakeOne();
        }
    }

    void pushEventMessage(const QByteArray &payload)
    {
        QMutexLocker locker(&m_mutex);
        if (m_eventInbox.size() < kMaxWorkerEventInbox) {
            m_eventInbox.append(payload);
            m_wake.wakeOne();
        }
    }

    void pushSignMessage(const QByteArray &payload)
    {
        QMutexLocker locker(&m_mutex);
        if (m_signInbox.size() < kMaxWorkerEventInbox) {
            m_signInbox.append(payload);
            m_wake.wakeOne();
        }
    }

    void wakeModify()
    {
        QMutexLocker locker(&m_mutex);
        m_modifyDirty = true;
        m_wake.wakeOne();
    }

    Snapshot takeSnapshot(quint64 knownPointTablesRevision)
    {
        QMutexLocker locker(&m_mutex);
        Snapshot out;
        out.nicUpA = m_nicUpA;
        out.nicUpB = m_nicUpB;
        out.witnessReachable = m_witnessReachable;
        out.modifyStoreEnabled = m_modifyStoreEnabled;
        out.modifyStoreReady = m_modifyStoreReady;
        out.modifyLoadedVersion = m_modifyLoadedVersion;
        out.modifyPersistedVersion = m_modifyPersistedVersion;
        out.modifyStoreWrites = m_modifyStoreWrites;
        out.modifyStoreRuntimeLoads = m_modifyStoreRuntimeLoads;
        out.modifyStoreFailures = m_modifyStoreFailures;
        out.modifyStoreLastFlushUs = m_modifyStoreLastFlushUs;
        out.modifyStoreError = m_modifyStoreError;
        out.nodeInfoWrites = m_nodeInfoWrites;
        out.nodeInfoFailures = m_nodeInfoFailures;
        out.eventStats = m_eventStats;
        out.signStats = m_signStats;
        out.pointTablesRevision = m_pointTablesRevision;
        if (m_pointTablesRevision != knownPointTablesRevision) {
            out.pointTablesUpdated = true;
            out.analogIds = m_analogIds;
            out.digitalIds = m_digitalIds;
            out.powerIds = m_powerIds;
        }
        return out;
    }

protected:
    void run() override
    {
        arp::db::Database nodeInfoDb;
        arp::db::Database modifyDb;
        arp::db::Database eventDb;
        arp::db::Database signDb;
        arp::db::Database configDb;
        NodeInfoWriter nodeInfo;
        ModifyLogStore modifyStore;
        EventSync events;
        SignSync signs;
        operate::ConfigWatch pointWatch(QStringList() << QStringLiteral("RTANALOG")
                                                      << QStringLiteral("RTDIGITAL")
                                                      << QStringLiteral("RTPOWER"));
        const bool watchPointTables
            = !m_options.dbConfig.isEmpty()
              && (!m_options.analogIds.empty() || !m_options.digitalIds.empty()
                  || !m_options.powerIds.empty() || m_options.points <= 0);
        bool pointWatchPrimed = false;
        quint32 fallbackConfigGen = 0x40000000u;
        qint64 lastConfigPollMs = -kConfigFallbackPollMs;
        qint64 lastConfigOpenRetryMs = -kConfigOpenRetryMs;
        qint64 lastWatchedPersistedVer = -1;
        quint64 lastWatchedResetGen = 0;
        quint64 localPointTablesRev = 0;
        std::vector<qint64> curAnalogIds = m_options.analogIds;
        std::vector<qint64> curDigitalIds = m_options.digitalIds;
        std::vector<qint64> curPowerIds = m_options.powerIds;

        if (!m_options.dbConfig.isEmpty()) {
            QString dbError;
            if (!nodeInfo.open(&nodeInfoDb, m_options.dbConfig, &dbError)) {
                std::fprintf(stderr, "%s: database not available yet: %s\n",
                             QCoreApplication::applicationName().toUtf8().constData(),
                             dbError.toUtf8().constData());
            }
            modifyStore.configure(&modifyDb, m_options.dbConfig);
            events.configure(&eventDb, m_options.dbConfig);
            signs.configure(&signDb, m_options.dbConfig);
        }

        const bool checkNicA = needsInterfaceCheck(m_options.localAddressA);
        const bool checkNicB = m_options.planeB && needsInterfaceCheck(m_options.localAddressB);
        const bool hasWitness = !m_options.witnessEndpoints.isEmpty();

        QElapsedTimer clock;
        clock.start();
        qint64 lastNicMs = -kCardPollPeriodMs;
        qint64 lastWitnessMs = -kWitnessHealthyPollMs;
        bool nicUpA = true;
        bool nicUpB = m_options.planeB;
        bool witnessProbedOnce = false;
        bool witnessUp = !hasWitness;
        int witnessFailStreak = 0;

        for (;;) {
            bool stopNow = false;
            bool hasNodeInfo = false;
            NodeInfoState desiredLocal;
            NodeInfoState desiredPeer;
            bool rolesResolved = false;
            bool localPrimary = false;
            QVector<QByteArray> inbox;
            QVector<QByteArray> signInbox;
            {
                QMutexLocker locker(&m_mutex);
                stopNow = m_stop;
                if (!stopNow) {
                    hasNodeInfo = m_hasNodeInfo;
                    desiredLocal = m_desiredLocal;
                    desiredPeer = m_desiredPeer;
                    rolesResolved = m_rolesResolved;
                    localPrimary = m_localPrimary;
                    inbox.swap(m_eventInbox);
                    signInbox.swap(m_signInbox);
                    m_modifyDirty = false;
                }
            }
            if (stopNow) {
                break;
            }

            const qint64 now = clock.elapsed();

            if ((checkNicA || checkNicB) && (now - lastNicMs >= kCardPollPeriodMs)) {
                lastNicMs = now;
                const QList<QNetworkInterface> interfaces = QNetworkInterface::allInterfaces();
                nicUpA = !checkNicA || interfaceOnline(interfaces, m_options.localAddressA);
                nicUpB = m_options.planeB
                         && (!checkNicB || interfaceOnline(interfaces, m_options.localAddressB));
            }

            const qint64 witnessInterval
                = witnessUp ? kWitnessHealthyPollMs : kWitnessUnhealthyPollMs;
            if (hasWitness && (!witnessProbedOnce || now - lastWitnessMs >= witnessInterval)) {
                lastWitnessMs = now;
                bool anyReachable = false;
                for (int i = 0; i < m_options.witnessEndpoints.size(); ++i) {
                    {
                        QMutexLocker locker(&m_mutex);
                        if (m_stop) {
                            stopNow = true;
                            break;
                        }
                    }
                    if (probeTcpEndpoint(m_options.witnessEndpoints.at(i))) {
                        anyReachable = true;
                        break;
                    }
                }
                if (stopNow) {
                    break;
                }
                if (anyReachable) {
                    witnessFailStreak = 0;
                    witnessUp = true;
                } else {
                    witnessFailStreak += 1;
                    if (!witnessProbedOnce || witnessFailStreak >= 2) {
                        witnessUp = false;
                    }
                }
                witnessProbedOnce = true;
            }

            bool immediateRework = false;
            if (!m_options.dbConfig.isEmpty()) {
                // 1) 启动初装：在锁外读库，持短锁并入唯一共享 ModifyServer。
                if (!modifyStore.ready() && m_modifyShared != nullptr) {
                    dbmodify::VersionSyncSnapshot initialSnap;
                    bool hasData = false;
                    if (modifyStore.readInitialSnapshot(now, &initialSnap, &hasData)) {
                        bool loadDisabled = false;
                        QString disableError;
                        qint64 appliedLoaded = 0;
                        qint64 appliedPersisted = 0;
                        {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            if (!hasData) {
                                m_modifyShared->storeReady = true;
                            } else if (m_modifyShared->server->currentVersion() == 0) {
                                const dbmodify::ApplyResult res
                                    = m_modifyShared->server->applySync(initialSnap);
                                if (res.ok) {
                                    m_modifyShared->stateRevision += 1;
                                    m_modifyShared->persistedVersion = res.version;
                                    m_modifyShared->storeReady = true;
                                    appliedLoaded = res.version;
                                    appliedPersisted = res.version;
                                } else {
                                    loadDisabled = true;
                                    disableError = res.message;
                                    m_modifyShared->storeReady = true;
                                }
                            } else {
                                m_modifyShared->needsFullDbRewrite = true;
                                m_modifyShared->storeReady = true;
                                appliedLoaded = initialSnap.currentVersion;
                                appliedPersisted = 0;
                                immediateRework = true;
                            }
                        }
                        if (loadDisabled) {
                            modifyStore.markLoadDisabled(disableError);
                        } else if (hasData) {
                            modifyStore.markLoadApplied(appliedLoaded, appliedPersisted);
                        }
                    }
                }

                // 2) 落库与全量覆写：持短锁切出增量或权威全量快照，锁外写库。
                if (modifyStore.ready() && modifyStore.enabled() && m_modifyShared != nullptr) {
                    bool needRewrite = false;
                    bool hasPayload = false;
                    quint64 targetResetGen = 0;
                    dbmodify::VersionSyncSnapshot snapToWrite;
                    {
                        QMutexLocker locker(&m_modifyShared->mutex);
                        needRewrite = m_modifyShared->needsFullDbRewrite
                            || (m_modifyShared->persistedResetGeneration
                                != m_modifyShared->resetGeneration);
                        targetResetGen = m_modifyShared->resetGeneration;
                        const qint64 serverVer = m_modifyShared->server->currentVersion();
                        const qint64 persistedVer = m_modifyShared->persistedVersion;
                        if (needRewrite) {
                            const dbmodify::SyncResult full
                                = m_modifyShared->server->syncAfter(0);
                            if (full.ok) {
                                snapToWrite = full.snapshot;
                                hasPayload = true;
                            }
                        } else if (serverVer > persistedVer) {
                            const dbmodify::SyncResult part
                                = m_modifyShared->server->syncAfter(persistedVer);
                            if (part.ok && part.snapshot.currentVersion > persistedVer) {
                                snapToWrite = part.snapshot;
                                hasPayload = true;
                            }
                        }
                    }
                    if (needRewrite && hasPayload) {
                        if (modifyStore.rewriteSnapshot(snapToWrite, now)) {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            if (m_modifyShared->resetGeneration == targetResetGen) {
                                m_modifyShared->persistedResetGeneration = targetResetGen;
                                m_modifyShared->persistedVersion = snapToWrite.currentVersion;
                                m_modifyShared->needsFullDbRewrite = false;
                                if (m_modifyShared->server->currentVersion()
                                    > snapToWrite.currentVersion) {
                                    immediateRework = true;
                                }
                            } else {
                                // 写库期间又发生了一次 resetToSnapshot，立即按新代次再覆写。
                                immediateRework = true;
                            }
                        }
                    } else if (!needRewrite && hasPayload) {
                        const ModifyLogStore::FlushOutcome outcome
                            = modifyStore.flushDelta(snapToWrite, now);
                        if (outcome == ModifyLogStore::FlushOutcome::Written) {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            if (m_modifyShared->resetGeneration == targetResetGen
                                && !m_modifyShared->needsFullDbRewrite) {
                                m_modifyShared->persistedVersion = std::max(
                                    m_modifyShared->persistedVersion, snapToWrite.currentVersion);
                            }
                        } else if (outcome == ModifyLogStore::FlushOutcome::ConflictNeedRewrite) {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            m_modifyShared->needsFullDbRewrite = true;
                            immediateRework = true;
                        }
                    }
                }

                // 3) 运行期读库轮询：仅当无待落库/待覆写任务时执行；锁外读库，持短锁原子核验状态代次。
                if (modifyStore.ready() && modifyStore.enabled() && !immediateRework
                    && m_modifyShared != nullptr) {
                    bool skipPoll = false;
                    bool forcePoll = false;
                    qint64 baseVersion = 0;
                    quint64 baseRev = 0;
                    quint64 baseResetGen = 0;
                    {
                        QMutexLocker locker(&m_modifyShared->mutex);
                        skipPoll = m_modifyShared->needsFullDbRewrite
                            || (m_modifyShared->persistedResetGeneration
                                != m_modifyShared->resetGeneration)
                            || (m_modifyShared->server->currentVersion()
                                > m_modifyShared->persistedVersion);
                        if (!skipPoll) {
                            forcePoll = m_modifyShared->forceImmediateDbPoll;
                            m_modifyShared->forceImmediateDbPoll = false;
                        }
                        baseVersion = m_modifyShared->server->currentVersion();
                        baseRev = m_modifyShared->stateRevision;
                        baseResetGen = m_modifyShared->resetGeneration;
                    }
                    if (!skipPoll) {
                        dbmodify::VersionSyncSnapshot polledSnap;
                        bool hasNew = false;
                        bool queriedDb = false;
                        const bool pollOk = modifyStore.readNewVersions(
                            baseVersion, now, &polledSnap, &hasNew, forcePoll, &queriedDb);
                        if (pollOk && hasNew) {
                            bool appliedOk = false;
                            bool applyFailed = false;
                            QString failMsg;
                            qint64 appliedVer = 0;
                            {
                                QMutexLocker locker(&m_modifyShared->mutex);
                                if (m_modifyShared->stateRevision == baseRev
                                    && m_modifyShared->resetGeneration == baseResetGen
                                    && m_modifyShared->server->currentVersion() == baseVersion) {
                                    const dbmodify::ApplyResult res
                                        = m_modifyShared->server->applySync(polledSnap);
                                    if (res.ok) {
                                        m_modifyShared->stateRevision += 1;
                                        m_modifyShared->persistedVersion = res.version;
                                        m_modifyShared->dbPollGeneration += 1;
                                        appliedOk = true;
                                        appliedVer = res.version;
                                    } else {
                                        applyFailed = true;
                                        failMsg = QStringLiteral("库里新的改库版本 %1 到 %2 无法装入：%3")
                                                      .arg(baseVersion + 1)
                                                      .arg(polledSnap.currentVersion)
                                                      .arg(res.message);
                                    }
                                } else {
                                    // 并发竞争（如主线程与外部工具同时产生 v+1，或期间发生 resetToSnapshot）：
                                    // 仅在内存权威态与库内新增区间完全一致时视作已落盘，否则以内存权威态为准
                                    // 触发全量原子覆写，杜绝主/工双向丢弃永久失步。
                                    bool matchesAuthoritative = false;
                                    if (m_modifyShared->resetGeneration == baseResetGen
                                        && m_modifyShared->server->currentVersion()
                                               == polledSnap.currentVersion) {
                                        const dbmodify::SyncResult cur
                                            = m_modifyShared->server->syncAfter(baseVersion);
                                        if (cur.ok
                                            && ModifyLogStore::snapshotsMatch(cur.snapshot,
                                                                              polledSnap)) {
                                            matchesAuthoritative = true;
                                        }
                                    }
                                    if (matchesAuthoritative) {
                                        m_modifyShared->persistedVersion = std::max(
                                            m_modifyShared->persistedVersion,
                                            polledSnap.currentVersion);
                                        m_modifyShared->dbPollGeneration += 1;
                                    } else {
                                        m_modifyShared->needsFullDbRewrite = true;
                                        immediateRework = true;
                                    }
                                }
                            }
                            if (appliedOk) {
                                modifyStore.noteRuntimePollApplied(appliedVer);
                            } else if (applyFailed) {
                                modifyStore.noteRuntimePollFailed(failMsg, now);
                            }
                        } else if (pollOk && queriedDb) {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            if (m_modifyShared->stateRevision == baseRev
                                && m_modifyShared->resetGeneration == baseResetGen
                                && m_modifyShared->server->currentVersion() == baseVersion) {
                                m_modifyShared->dbPollGeneration += 1;
                            } else if (forcePoll) {
                                m_modifyShared->forceImmediateDbPoll = true;
                            }
                        } else if (forcePoll) {
                            QMutexLocker locker(&m_modifyShared->mutex);
                            m_modifyShared->forceImmediateDbPoll = true;
                        }
                    }
                }

                if (hasNodeInfo && nodeInfo.enabled()) {
                    nodeInfo.update(m_options.nodeName, desiredLocal, m_options.peerName,
                                    desiredPeer, now);
                }
                for (int i = 0; i < inbox.size(); ++i) {
                    events.handleMessage(inbox.at(i), now, m_bus, m_options.busName);
                }
                events.tick(now, rolesResolved, m_bus, m_options.busName);
                for (int i = 0; i < signInbox.size(); ++i) {
                    signs.handleMessage(signInbox.at(i), now, m_bus, m_options.busName);
                }
                signs.tick(now, rolesResolved, localPrimary, m_bus, m_options.busName);

                // 4) 点表配置订阅（RTANALOG/RTDIGITAL/RTPOWER）：监听段头 configStamp 与本地改库日志版本，
                //    在线增删测点后增量或全量重读点号集合并推给主线程 ImageSync，不再仅启动加载一次。
                if (watchPointTables) {
                    if (!configDb.isOpen() && (now - lastConfigOpenRetryMs >= kConfigOpenRetryMs)) {
                        lastConfigOpenRetryMs = now;
                        QString openErr;
                        if (!configDb.loadFromIni(m_options.dbConfig, &openErr)
                            || !configDb.open(&openErr)) {
                            configDb.close();
                        }
                    }
                    if (configDb.isOpen()) {
                        if (!pointWatchPrimed) {
                            qint64 initialVer = 0;
                            QString initErr;
                            const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
                            std::vector<qint64> initAnalog = curAnalogIds;
                            std::vector<qint64> initDigital = curDigitalIds;
                            std::vector<qint64> initPower = curPowerIds;
                            if (operate::readConfigVersion(&configDb, &initialVer, &initErr)
                                && loadPointTableIds(configDb, QStringList(), &initAnalog,
                                                     &initDigital, &initPower, &initErr)) {
                                pointWatch.markLoaded(stamp.generation, initialVer);
                                pointWatchPrimed = true;
                                lastWatchedPersistedVer = modifyStore.persistedVersion();
                                if (m_modifyShared != nullptr) {
                                    QMutexLocker sharedLock(&m_modifyShared->mutex);
                                    lastWatchedResetGen = m_modifyShared->persistedResetGeneration;
                                }
                                if (initAnalog != curAnalogIds || initDigital != curDigitalIds
                                    || initPower != curPowerIds) {
                                    curAnalogIds.swap(initAnalog);
                                    curDigitalIds.swap(initDigital);
                                    curPowerIds.swap(initPower);
                                    localPointTablesRev += 1;
                                }
                            } else {
                                configDb.close();
                                lastConfigOpenRetryMs = now;
                            }
                        } else {
                            const rtdb::ConfigStamp stamp = rtdb::RtdbMng::instance().configStamp();
                            const qint64 curPersistedVer = modifyStore.persistedVersion();
                            quint64 curPersistedReset = lastWatchedResetGen;
                            if (m_modifyShared != nullptr) {
                                QMutexLocker sharedLock(&m_modifyShared->mutex);
                                curPersistedReset = m_modifyShared->persistedResetGeneration;
                            }
                            const bool localModifyMoved
                                = (curPersistedVer != lastWatchedPersistedVer)
                                  || (curPersistedReset != lastWatchedResetGen);
                            lastWatchedPersistedVer = curPersistedVer;
                            lastWatchedResetGen = curPersistedReset;

                            bool shouldCheck = false;
                            quint32 checkGen = 0;
                            qint64 checkVer = 0;
                            if (stamp.generation != 0 && pointWatch.changed(stamp.generation)) {
                                shouldCheck = true;
                                checkGen = stamp.generation;
                                checkVer = stamp.version;
                            } else if (localModifyMoved
                                       || (stamp.generation == 0
                                           && (now - lastConfigPollMs >= kConfigFallbackPollMs))) {
                                lastConfigPollMs = now;
                                qint64 dbVer = 0;
                                QString verErr;
                                if (operate::readConfigVersion(&configDb, &dbVer, &verErr)) {
                                    if (dbVer != pointWatch.loadedVersion() || curPersistedReset > 0) {
                                        if (dbVer != pointWatch.loadedVersion()) {
                                            shouldCheck = true;
                                            checkGen = ++fallbackConfigGen;
                                            checkVer = dbVer;
                                        }
                                    }
                                } else {
                                    configDb.close();
                                    lastConfigOpenRetryMs = now;
                                }
                            }

                            if (shouldCheck && configDb.isOpen()) {
                                QString why;
                                QString watchErr;
                                if (pointWatch.needsReload(checkGen, checkVer, &configDb, &why,
                                                           &watchErr)) {
                                    std::vector<qint64> nextAnalog = curAnalogIds;
                                    std::vector<qint64> nextDigital = curDigitalIds;
                                    std::vector<qint64> nextPower = curPowerIds;
                                    QString loadErr;
                                    if (loadPointTableIds(configDb, pointWatch.lastChangedTables(),
                                                          &nextAnalog, &nextDigital, &nextPower,
                                                          &loadErr)) {
                                        pointWatch.reloaded(checkGen, checkVer);
                                        if (nextAnalog != curAnalogIds
                                            || nextDigital != curDigitalIds
                                            || nextPower != curPowerIds) {
                                            curAnalogIds.swap(nextAnalog);
                                            curDigitalIds.swap(nextDigital);
                                            curPowerIds.swap(nextPower);
                                            localPointTablesRev += 1;
                                            if (!m_options.configCachePath.isEmpty()) {
                                                PairNodeOptions cached = m_options;
                                                cached.analogIds = curAnalogIds;
                                                cached.digitalIds = curDigitalIds;
                                                cached.powerIds = curPowerIds;
                                                saveNodeConfigCache(m_options.configCachePath,
                                                                    cached, nullptr);
                                            }
                                        }
                                    } else {
                                        configDb.close();
                                        lastConfigOpenRetryMs = now;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            {
                QMutexLocker locker(&m_mutex);
                m_nicUpA = nicUpA;
                m_nicUpB = nicUpB;
                m_witnessReachable = witnessUp;
                m_modifyStoreEnabled = modifyStore.enabled();
                m_modifyStoreReady = m_options.dbConfig.isEmpty() || modifyStore.ready();
                m_modifyLoadedVersion = modifyStore.loadedVersion();
                m_modifyPersistedVersion = modifyStore.persistedVersion();
                m_modifyStoreWrites = modifyStore.writes();
                m_modifyStoreRuntimeLoads = modifyStore.runtimeLoads();
                m_modifyStoreFailures = modifyStore.failures();
                m_modifyStoreLastFlushUs = modifyStore.lastFlushUs();
                m_modifyStoreError = modifyStore.lastError();
                m_nodeInfoWrites = nodeInfo.writes();
                m_nodeInfoFailures = nodeInfo.failures();
                m_eventStats = events.stats();
                m_signStats = signs.stats();
                if (m_pointTablesRevision != localPointTablesRev) {
                    m_pointTablesRevision = localPointTablesRev;
                    m_analogIds = curAnalogIds;
                    m_digitalIds = curDigitalIds;
                    m_powerIds = curPowerIds;
                }
                if (m_stop) {
                    break;
                }
                if (m_eventInbox.isEmpty() && m_signInbox.isEmpty() && !m_modifyDirty
                    && !immediateRework) {
                    m_wake.wait(&m_mutex, 50);
                }
            }
        }

        configDb.close();
        signDb.close();
        eventDb.close();
        modifyDb.close();
        nodeInfoDb.close();
    }

private:
    PairNodeOptions m_options;
    netbus::NetBus *m_bus;
    ModifySharedState *m_modifyShared;
    QMutex m_mutex;
    QWaitCondition m_wake;
    bool m_stop;
    bool m_hasNodeInfo;
    NodeInfoState m_desiredLocal;
    NodeInfoState m_desiredPeer;
    bool m_rolesResolved;
    bool m_localPrimary;
    QVector<QByteArray> m_eventInbox;
    QVector<QByteArray> m_signInbox;
    bool m_modifyDirty;
    bool m_nicUpA;
    bool m_nicUpB;
    bool m_witnessReachable;
    bool m_modifyStoreEnabled;
    bool m_modifyStoreReady;
    qint64 m_modifyLoadedVersion;
    qint64 m_modifyPersistedVersion;
    int m_modifyStoreWrites;
    int m_modifyStoreRuntimeLoads;
    int m_modifyStoreFailures;
    qint64 m_modifyStoreLastFlushUs;
    QString m_modifyStoreError;
    int m_nodeInfoWrites;
    int m_nodeInfoFailures;
    EventSyncStats m_eventStats;
    SignSyncStats m_signStats;
    quint64 m_pointTablesRevision;
    std::vector<qint64> m_analogIds;
    std::vector<qint64> m_digitalIds;
    std::vector<qint64> m_powerIds;
};

StandbyPairNode::StandbyPairNode(const PairNodeOptions &options)
    : m_options(options)
    , m_machine()
    , m_bus()
    , m_sync()
    , m_modifyServer()
    , m_modify(&m_modifyServer)
    , m_modifyShared(new ModifySharedState(&m_modifyServer, options.dbConfig.isEmpty()))
    , m_relay()
    , m_worker()
    , m_rolesResolved(false)
    , m_localPrimary(false)
    , m_lastCommitError()
    , m_modifyStoreEnabled(!options.dbConfig.isEmpty())
    , m_modifyStoreReady(options.dbConfig.isEmpty())
    , m_modifyLoadedVersion(0)
    , m_modifyPersistedVersion(0)
    , m_modifyStoreWrites(0)
    , m_modifyStoreRuntimeLoads(0)
    , m_modifyStoreFailures(0)
    , m_modifyStoreLastFlushUs(0)
    , m_modifyStoreError()
    , m_nodeInfoWrites(0)
    , m_nodeInfoFailures(0)
    , m_eventStats()
    , m_signStats()
    , m_lastPeerHeartbeatMs(-1)
    , m_firstPeerHeartbeatMs(-1)
    , m_lastBidirectionalAckMs(-1)
    , m_localHeartbeatSeq(0)
    , m_lastPeerHeartbeatSeq(0)
    , m_lastAckedLocalSeq(0)
    , m_peerLinkBidirectional(true)
    , m_witnessReachable(options.witnessEndpoints.isEmpty())
    , m_peerCard1(CardStatusOffline)
    , m_peerCard2(CardStatusOffline)
    , m_syncRole(RoleUnknown)
    , m_lastStatusMs(-kStatusPeriodMs)
    , m_localInfo()
    , m_peerInfo()
    , m_started(false)
    , m_peerSeen(false)
    , m_lastHeartbeatMs(-kHeartbeatPeriodMs)
    , m_lastStatusKey()
    , m_card1(CardStatusOnline)
    , m_card2(options.planeB ? CardStatusOnline : CardStatusOffline)
    , m_nicUpA(true)
    , m_nicUpB(options.planeB)
    , m_cutA(false)
    , m_cutB(false)
    , m_dropInbound(false)
    , m_stopRequested(false)
    , m_commandCursor()
    , m_commandCursorReady(false)
    , m_publishedRole(-1)
    , m_publishedEpoch(0)
    , m_lastRoleLeaseMs(-kHeartbeatPeriodMs)
    , m_lastSyncEpoch(0)
    , m_localTieNonce(0)
    , m_peerTieNonce(0)
    , m_retiredPeerNonces()
    , m_pointTablesRevision(0)
{
    while (m_localTieNonce == 0) {
        m_localTieNonce = QRandomGenerator::global()->generate64();
    }
}

PairNodeOptions StandbyPairNode::optionsFromArguments(const QStringList &arguments)
{
    PairNodeOptions options;
    // 该入口仅供自检子进程解析参数使用，允许接收自检控制命令。
    options.allowTestCommands = true;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString &name = arguments.at(i);
        if (name == QLatin1String("--attach")) {
            options.attachRealtime = true;
            continue;
        }
        if (name == QLatin1String("--no-sticky")) {
            options.stickyMaster = false;
            continue;
        }
        if (i + 1 >= arguments.size()) {
            break;
        }
        const QString &value = arguments.at(i + 1);
        if (name == QLatin1String("--instance")) {
            options.instance = value;
        } else if (name == QLatin1String("--name")) {
            options.nodeName = value;
        } else if (name == QLatin1String("--master-name")) {
            options.masterNodeName = value;
        } else if (name == QLatin1String("--host-prop")) {
            options.hostSlaveProp = value.toInt();
        } else if (name == QLatin1String("--peer-prop")) {
            options.peerHostSlaveProp = value.toInt();
        } else if (name == QLatin1String("--port-local-a")) {
            options.localPortA = value.toInt();
        } else if (name == QLatin1String("--port-peer-a")) {
            options.peerPortA = value.toInt();
        } else if (name == QLatin1String("--port-local-b")) {
            options.localPortB = value.toInt();
        } else if (name == QLatin1String("--port-peer-b")) {
            options.peerPortB = value.toInt();
        } else if (name == QLatin1String("--points")) {
            options.points = value.toInt();
        } else if (name == QLatin1String("--status-file")) {
            options.statusFile = value;
        } else if (name == QLatin1String("--db-config")) {
            options.dbConfig = value;
        } else if (name == QLatin1String("--peer-name")) {
            options.peerName = value;
        } else if (name == QLatin1String("--bus-name")) {
            options.busName = value;
        } else if (name == QLatin1String("--start-wait-ms")) {
            const qint64 waitMs = value.toLongLong();
            if (waitMs > 0) {
                options.startWaitMs = waitMs;
            }
        } else if (name == QLatin1String("--confirm-ms")) {
            const qint64 confirmMs = value.toLongLong();
            if (confirmMs >= 0) {
                options.roleChangeConfirmMs = confirmMs;
            }
        } else if (name == QLatin1String("--witness")) {
            appendWitnessList(value, &options.witnessEndpoints);
        } else {
            continue;
        }
        i += 1;
    }
    return options;
}

StandbyPairNode::~StandbyPairNode()
{
    if (m_worker) {
        m_worker->requestStop();
        m_worker->wait(5000);
        m_worker.reset();
    }
    m_bus.stopTransport();
    rtdb::RtdbMng::instance().close();
}

bool StandbyPairNode::setupRealtime()
{
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    const std::string instance = m_options.instance.toStdString();
    bool ok = false;
    if (m_options.attachRealtime) {
        // 产品部署：段由 arp_rtdbmng 建，节点与 scada 一起附着。宿主可能还在启动，等一会儿。
        QElapsedTimer clock;
        clock.start();
        while (!ok && g_stopSignal == 0 && clock.elapsed() < kAttachWaitMs) {
            const rtdb::WriteStatus status = realtime.attachShared(instance);
            ok = status == rtdb::kOk;
            if (!ok) {
                if (status == rtdb::kBadLayout) {
                    break;
                }
                QThread::msleep(100);
            }
        }
    } else {
        ok = realtime.createShared(instance, nodeCapacity(m_options.points)) == rtdb::kOk;
    }
    if (ok) {
        // 启动瞬间立即写入 fail-safe 备机态与双机标志，避免主备判定尚未收敛前采集/SCADA 双边上岗。
        realtime.publishNodeRole(rtdb::NodeRoleStandby, 0, rtdb::RtdbMng::monotonicNowMs(), true);
        m_publishedRole = rtdb::NodeRoleStandby;
        m_publishedEpoch = 0;
        rtdb::WriteStatus cmdSt = rtdb::kNotOpen;
        const rtdb::QueueCursor cur = realtime.cursorAtEnd(rtdb::kQueueCommand, &cmdSt);
        if (cmdSt == rtdb::kOk) {
            m_commandCursor = cur;
            m_commandCursorReady = true;
        }
    }
    return ok;
}

void StandbyPairNode::setupMachine()
{
    const QString peerName = m_options.peerName.trimmed().isEmpty()
                                 ? QStringLiteral("peer")
                                 : m_options.peerName.trimmed();
    const int initialCard2 = m_options.planeB ? CardStatusOnline : CardStatusOffline;
    m_localInfo = makeNode(m_options.hostSlaveProp, m_options.nodeName,
                           CardStatusOnline, initialCard2, m_options.planeB);
    m_peerInfo = makeNode(m_options.peerHostSlaveProp, peerName,
                          CardStatusOnline, initialCard2, m_options.planeB);
    m_machine.setHeartbeatTimeoutMs(kHeartbeatTimeoutMs);
    m_machine.setStickyMaster(m_options.stickyMaster);
    m_machine.setDeterministicTieBreak(true);
    m_machine.setTieBreakNonces(m_localTieNonce, m_peerTieNonce);
    m_machine.setRoleChangeConfirmMs(m_options.roleChangeConfirmMs);
    m_machine.setWitnessState(!m_options.witnessEndpoints.isEmpty(), m_witnessReachable);
    m_machine.setSysInfo(dualSys(m_options.masterNodeName, m_options.planeB));
    m_machine.setLocalNode(m_localInfo);
    m_machine.setPeerNode(m_peerInfo);
    m_machine.setLocalCommPort(makePort(1, 2, m_options.planeB));
    m_machine.setPeerCommPort(makePort(2, 1, m_options.planeB));
    m_machine.setLocalUnit(makeUnit(1, 2, m_options.planeB));
    m_machine.setPeerUnit(makeUnit(2, 1, m_options.planeB));
}

bool StandbyPairNode::startNetwork()
{
    netbus::TransportParams params;
    params.planes[0] = planeAddress(m_options.localAddressA, m_options.localPortA,
                                    m_options.peerAddressA, m_options.peerPortA);
    if (m_options.planeB) {
        params.planes[1] = planeAddress(m_options.localAddressB, m_options.localPortB,
                                        m_options.peerAddressB, m_options.peerPortB);
    } else if (!m_bus.setLayout(netbus::kNetLayoutSingleA)) {
        return false;
    }
    params.heartbeatMs = 200;
    // 任一平面的端口绑不上时 netbus 整体拒绝启动：不带传输运行的节点收不到心跳，
    // 会自己升主，所以这里必须让调用方知道。同时注册 TCP 与 UDP 通道：心跳双发，避免大流量 TCP 队头阻塞。
    return m_bus.registerProcess(m_options.busName, netbus::kBusTcp)
        && m_bus.registerProcess(m_options.busName, netbus::kBusUdp)
        && m_bus.startTransport(params);
}

void StandbyPairNode::updateCards()
{
    // 网卡状态只看本机的网卡，不看对端是否可达。对端死掉时本机的平面也会断，那不是本机网卡故障。
    const int card1 = (!m_cutA && m_nicUpA) ? CardStatusOnline : CardStatusOffline;
    const int card2
        = (m_options.planeB && !m_cutB && m_nicUpB) ? CardStatusOnline : CardStatusOffline;
    if (card1 == m_card1 && card2 == m_card2) {
        return;
    }
    m_card1 = card1;
    m_card2 = card2;
    m_localInfo.card1Status = NumberField::of(card1);
    m_localInfo.card2Status = NumberField::of(card2);
    m_machine.setLocalNode(m_localInfo);
}

void StandbyPairNode::handleCommands(qint64 nowMs)
{
    if (!m_options.allowTestCommands) {
        return;
    }
    rtdb::RtdbMng &realtime = rtdb::RtdbMng::instance();
    if (!m_commandCursorReady) {
        rtdb::WriteStatus cmdSt = rtdb::kNotOpen;
        const rtdb::QueueCursor cur = realtime.cursorAtEnd(rtdb::kQueueCommand, &cmdSt);
        if (cmdSt != rtdb::kOk) {
            return;
        }
        m_commandCursor = cur;
        m_commandCursorReady = true;
    }
    std::vector<rtdb::CommandValue> commands;
    std::uint64_t lost = 0;
    realtime.readCommandSince(&m_commandCursor, &commands, 64, &lost);
    if (!m_options.attachRealtime) {
        // 自己建的段没有 scada 取命令，读过的取掉，免得队列满。
        rtdb::CommandValue drained;
        while (realtime.popCommand(&drained)) {
        }
    }
    for (const rtdb::CommandValue &command : commands) {
        if (command.controlStep != kNodeCommandStep) {
            continue;
        }
        switch (static_cast<int>(command.CTRLSIGNALID)) {
        case PairCommandCutA:
            m_cutA = true;
            m_bus.disconnectPlane(netbus::kNetA);
            break;
        case PairCommandConnectA:
            m_cutA = false;
            m_bus.connectPlane(netbus::kNetA);
            break;
        case PairCommandCutB:
            m_cutB = true;
            m_bus.disconnectPlane(netbus::kNetB);
            break;
        case PairCommandConnectB:
            m_cutB = false;
            m_bus.connectPlane(netbus::kNetB);
            break;
        case PairCommandStop:
            m_stopRequested = true;
            break;
        case PairCommandDropSyncFrames:
            m_sync.dropNextFrames(5);
            break;
        case PairCommandCommitTestModify:
            commitTestModify(command, nowMs);
            break;
        case PairCommandDropInbound:
            m_dropInbound = true;
            break;
        case PairCommandRestoreInbound:
            m_dropInbound = false;
            break;
        default:
            break;
        }
    }
}

void StandbyPairNode::sendHeartbeat()
{
    // 心跳带上角色、两张网卡状态、任期号、本机序号、对端序号回执与进程随机仲裁令牌，同时走 UDP + TCP 优先通道。
    m_localHeartbeatSeq += 1;
    const QString text = QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8")
                             .arg(QLatin1String(kHeartbeatTag))
                             .arg(static_cast<int>(m_machine.localRole()))
                             .arg(m_card1)
                             .arg(m_card2)
                             .arg(m_machine.localEpoch())
                             .arg(m_localHeartbeatSeq)
                             .arg(m_lastPeerHeartbeatSeq)
                             .arg(m_localTieNonce);
    const QByteArray wire = text.toLatin1();
    const QString &name = m_options.busName;
    const netbus::NodeEndpoint endpoint = netbus::NodeEndpoint::fieldNamePlaceholder();
    m_bus.sendPriority(name, name, netbus::kBusUdp, endpoint, wire);
    m_bus.sendPriority(name, name, netbus::kBusTcp, endpoint, wire);
}

void StandbyPairNode::processHeartbeatPayload(const QByteArray &payload, qint64 nowMs)
{
    const QStringList parts = QString::fromLatin1(payload).split(QLatin1Char(' '));
    if (parts.size() < 4) {
        return;
    }
    const quint64 peerNonce = parts.size() >= 8 ? parts.at(7).toULongLong() : 0;
    if (peerNonce != 0 && m_retiredPeerNonces.contains(peerNonce)) {
        // 丢弃已退役旧对端进程残留在另一传输平面缓冲区里的滞后幽灵心跳，防止回退新对端序号与角色。
        return;
    }

    bool peerRestarted = false;
    if (peerNonce != 0 && peerNonce != m_peerTieNonce) {
        if (m_peerTieNonce != 0) {
            peerRestarted = true;
            if (!m_retiredPeerNonces.contains(m_peerTieNonce)) {
                if (m_retiredPeerNonces.size() >= kMaxRetiredPeerNonces) {
                    m_retiredPeerNonces.removeFirst();
                }
                m_retiredPeerNonces.append(m_peerTieNonce);
            }
            // 对端快速重启（即使旧序号 <= 16 且未触发心跳超时）：立即同步重置双向心跳追踪状态，
            // 防止本端继续回传旧大序号 peerAck 致使新对端或健康主机误判单向断链主动降备。
            m_lastPeerHeartbeatSeq = 0;
            m_lastAckedLocalSeq = 0;
            m_firstPeerHeartbeatMs = nowMs;
            m_lastBidirectionalAckMs = -1;
        }
        m_peerTieNonce = peerNonce;
        m_machine.setTieBreakNonces(m_localTieNonce, m_peerTieNonce);
    }

    bool cardsChanged = false;
    const Role reportedRole = static_cast<Role>(parts.at(1).toInt());
    const int card1 = parts.at(2).toInt();
    const int card2 = parts.at(3).toInt();
    if (card1 != m_peerCard1 || card2 != m_peerCard2) {
        m_peerCard1 = card1;
        m_peerCard2 = card2;
        m_peerInfo.card1Status = NumberField::of(m_peerCard1);
        m_peerInfo.card2Status = NumberField::of(m_peerCard2);
        cardsChanged = true;
    }

    quint32 peerEpoch = 0;
    if (parts.size() >= 5) {
        peerEpoch = parts.at(4).toUInt();
    }
    if (parts.size() >= 7) {
        const quint64 peerSeq = parts.at(5).toULongLong();
        const quint64 peerAck = parts.at(6).toULongLong();
        if (peerSeq > 0) {
            if (peerRestarted) {
                m_lastPeerHeartbeatSeq = peerSeq;
            } else if (m_lastPeerHeartbeatSeq > 16 && peerSeq + 16 < m_lastPeerHeartbeatSeq) {
                // 兼容不带 peerNonce 的旧格式心跳：序号大幅回落时重置追踪基准；忽略 1~16 帧轻微乱序。
                m_lastPeerHeartbeatSeq = peerSeq;
                m_lastAckedLocalSeq = 0;
                m_firstPeerHeartbeatMs = nowMs;
                m_lastBidirectionalAckMs = -1;
            } else if (peerSeq > m_lastPeerHeartbeatSeq) {
                m_lastPeerHeartbeatSeq = peerSeq;
            }
        }
        if (peerAck > m_lastAckedLocalSeq && peerAck <= m_localHeartbeatSeq) {
            m_lastAckedLocalSeq = peerAck;
            m_lastBidirectionalAckMs = nowMs;
        }
    }
    m_machine.setPeerReportedRole(reportedRole, peerEpoch);

    if (m_firstPeerHeartbeatMs < 0) {
        m_firstPeerHeartbeatMs = nowMs;
    }
    m_lastPeerHeartbeatMs = nowMs;
    m_machine.markHeartbeat(MachineSidePeer, nowMs);
    if (cardsChanged) {
        m_machine.setPeerNode(m_peerInfo);
    }
    m_peerSeen = true;
    if (peerRestarted) {
        // 立刻回发一帧携带新 m_lastPeerHeartbeatSeq 的心跳，使重启后的对端首拍即获合法双向确认。
        sendHeartbeat();
        m_lastHeartbeatMs = nowMs;
    }
}

void StandbyPairNode::updateLinkBidirectionality(qint64 nowMs)
{
    if (!m_peerSeen || !peerAlive(nowMs)) {
        if (m_lastPeerHeartbeatMs >= 0 && !peerAlive(nowMs)) {
            m_firstPeerHeartbeatMs = -1;
            m_lastBidirectionalAckMs = -1;
            m_lastPeerHeartbeatSeq = 0;
            m_lastAckedLocalSeq = 0;
            m_machine.setPeerReportedRole(RoleUnknown, 0);
        }
        m_peerLinkBidirectional = true;
        m_machine.setPeerLinkBidirectional(true);
        return;
    }
    bool bidirectional = true;
    if (m_localHeartbeatSeq >= 3) {
        if (m_lastBidirectionalAckMs >= 0) {
            bidirectional = (nowMs - m_lastBidirectionalAckMs) <= kHeartbeatTimeoutMs;
        } else if (m_firstPeerHeartbeatMs >= 0) {
            bidirectional = (nowMs - m_firstPeerHeartbeatMs) <= kHeartbeatTimeoutMs;
        }
    }
    m_peerLinkBidirectional = bidirectional;
    m_machine.setPeerLinkBidirectional(bidirectional);
}

void StandbyPairNode::receiveMessages(qint64 nowMs)
{
    const QString &name = m_options.busName;
    netbus::Message message;
    while (m_bus.receive(name, netbus::kBusUdp, &message)) {
        if (m_dropInbound) {
            continue;
        }
        if (message.payload.startsWith(kHeartbeatTag)) {
            processHeartbeatPayload(message.payload, nowMs);
        }
    }
    while (m_bus.receive(name, netbus::kBusTcp, &message)) {
        if (m_dropInbound) {
            continue;
        }
        const QByteArray &payload = message.payload;
        if (payload.startsWith(kHeartbeatTag)) {
            processHeartbeatPayload(payload, nowMs);
        } else if (ImageSync::isSyncMessage(payload)) {
            m_sync.handleMessage(payload, m_syncRole == RoleMaster, nowMs, &m_bus, name);
        } else if (ModifySync::isModifyMessage(payload)) {
            if (m_modifyStoreReady) {
                bool wakeWorker = false;
                {
                    QMutexLocker locker(&m_modifyShared->mutex);
                    m_modify.setDbPollState(
                        m_modifyStoreEnabled && !m_options.dbConfig.isEmpty(),
                        m_modifyShared->dbPollGeneration);
                    const qint64 beforeVer = m_modifyServer.currentVersion();
                    const quint64 beforeReset = m_modify.resetGeneration();
                    m_modify.handleMessage(payload, nowMs, &m_bus, name);
                    const qint64 afterVer = m_modifyServer.currentVersion();
                    const quint64 afterReset = m_modify.resetGeneration();
                    if (afterReset != beforeReset) {
                        m_modifyShared->stateRevision += 1;
                        m_modifyShared->resetGeneration += 1;
                        m_modifyShared->needsFullDbRewrite = true;
                        wakeWorker = true;
                    } else if (afterVer != beforeVer) {
                        m_modifyShared->stateRevision += 1;
                        wakeWorker = true;
                    }
                    if (m_modify.takeUrgentDbPollRequest()) {
                        m_modifyShared->forceImmediateDbPoll = true;
                        wakeWorker = true;
                    }
                }
                if (wakeWorker && m_worker) {
                    m_worker->wakeModify();
                }
            }
        } else if (EventSync::isEventMessage(payload)) {
            if (m_worker) {
                m_worker->pushEventMessage(payload);
            }
        } else if (SignSync::isSignMessage(payload)) {
            if (m_worker) {
                m_worker->pushSignMessage(payload);
            }
        } else if (StateRelay::isRelayMessage(payload)) {
            m_relay.handleMessage(payload);
        }
    }
}

void StandbyPairNode::enqueueNodeInfo(qint64 nowMs)
{
    if (!m_started || !m_worker || m_options.dbConfig.isEmpty()) {
        return;
    }
    NodeInfoState local;
    local.mainSlaveStatus = m_machine.suggestedMainSlaveStatus(MachineSideLocal);
    local.nodeStatus = kNodeStatusOnline;
    local.card1Status = m_card1;
    local.card2Status = m_card2;
    // 对端：心跳超时就记离线，运行主备记未定，网卡按最后一次心跳报的。
    const bool alive = peerAlive(nowMs);
    NodeInfoState peer;
    peer.mainSlaveStatus
        = alive ? m_machine.suggestedMainSlaveStatus(MachineSidePeer) : kMainSlaveStatusUnknown;
    peer.nodeStatus = alive ? kNodeStatusOnline : kNodeStatusOffline;
    peer.card1Status = alive ? m_peerCard1 : CardStatusOffline;
    peer.card2Status = alive ? m_peerCard2 : CardStatusOffline;
    m_worker->setNodeInfo(local, peer);
}

void StandbyPairNode::syncWorkerState()
{
    if (!m_worker) {
        return;
    }
    const AsyncWorker::Snapshot snap = m_worker->takeSnapshot(m_pointTablesRevision);
    m_nicUpA = snap.nicUpA;
    m_nicUpB = snap.nicUpB;
    m_witnessReachable = snap.witnessReachable;
    m_machine.setWitnessState(!m_options.witnessEndpoints.isEmpty(), m_witnessReachable);

    m_modifyStoreEnabled = snap.modifyStoreEnabled;
    m_modifyStoreReady = snap.modifyStoreReady;
    m_modifyLoadedVersion = snap.modifyLoadedVersion;
    m_modifyPersistedVersion = snap.modifyPersistedVersion;
    m_modifyStoreWrites = snap.modifyStoreWrites;
    m_modifyStoreRuntimeLoads = snap.modifyStoreRuntimeLoads;
    m_modifyStoreFailures = snap.modifyStoreFailures;
    m_modifyStoreLastFlushUs = snap.modifyStoreLastFlushUs;
    m_modifyStoreError = snap.modifyStoreError;
    m_nodeInfoWrites = snap.nodeInfoWrites;
    m_nodeInfoFailures = snap.nodeInfoFailures;
    m_eventStats = snap.eventStats;
    m_signStats = snap.signStats;
    if (snap.pointTablesUpdated && snap.pointTablesRevision != m_pointTablesRevision) {
        m_pointTablesRevision = snap.pointTablesRevision;
        m_sync.setIds(ImageAnalog, snap.analogIds);
        m_sync.setIds(ImageDigital, snap.digitalIds);
        m_sync.setIds(ImagePower, snap.powerIds);
    }
}

bool StandbyPairNode::peerAlive(qint64 nowMs) const
{
    return m_lastPeerHeartbeatMs >= 0 && nowMs - m_lastPeerHeartbeatMs <= kHeartbeatTimeoutMs;
}

void StandbyPairNode::updateModifyRoles(qint64 nowMs)
{
    // 改库同步按 dbsync 的规则判角色：本机与对端各一条记录，MAINSLAVESTATUS 取与写回 RTNODEINFO
    // 相同的值（对端心跳超时记未定），HOSTSLAVEPROP 取配置。NODEID 只在本节点内区分两条记录。
    QVector<dbsync::NodeRoleRecord> nodes(2);
    nodes[0].nodeId = kModifyLocalNodeId;
    nodes[0].hostSlaveProp = m_options.hostSlaveProp;
    nodes[0].mainSlaveStatus = dbsync::OptInt::of(
        m_started ? m_machine.suggestedMainSlaveStatus(MachineSideLocal) : kMainSlaveStatusUnknown);
    nodes[1].nodeId = kModifyPeerNodeId;
    nodes[1].hostSlaveProp = m_options.peerHostSlaveProp;
    nodes[1].mainSlaveStatus = dbsync::OptInt::of(
        m_started && peerAlive(nowMs) ? m_machine.suggestedMainSlaveStatus(MachineSidePeer)
                                      : kMainSlaveStatusUnknown);
    m_modify.setRoles(nodes, kModifyLocalNodeId);
    const dbsync::RoleDecision decision = dbsync::resolveNodeRoles(nodes);
    m_rolesResolved = decision.ok && !decision.standbyNodeIds.isEmpty();
    m_localPrimary = m_rolesResolved && decision.primaryNodeId == kModifyLocalNodeId;
    if (m_worker) {
        m_worker->setRolesResolved(m_rolesResolved, m_localPrimary);
    }
}

void StandbyPairNode::commitTestModify(const rtdb::CommandValue &command, qint64 nowMs)
{
    const int items = std::max(1, std::min(500, static_cast<int>(command.SETTINGVALUE)));
    const int chars = std::max(0, std::min(1024, static_cast<int>(command.OPERTYPE)));
    const qint64 batchNo = static_cast<qint64>(m_modify.stats().commits) + 1;
    dbmodify::OnlineModifyBatch batch;
    batch.modifyContent = dbmodify::Nullable<QString>::from(
        QStringLiteral("selftest batch %1").arg(batchNo));
    batch.saveHistory = 1;
    batch.modifyUser = QStringLiteral("selftest");
    batch.saveUser = QStringLiteral("selftest");
    batch.indexType = 1;
    for (int i = 0; i < items; ++i) {
        dbmodify::OnlineModifyItem item;
        item.tableType = 1;
        item.tableId = 1;
        item.recordId = i + 1;
        item.modifyType = 2;
        item.dbType = 1;
        item.contentBefore = dbmodify::Nullable<QString>::from(QStringLiteral("0"));
        if (chars > 0) {
            item.contentAfter = dbmodify::Nullable<QString>::from(
                QString(chars, QLatin1Char(static_cast<char>('a' + (batchNo + i) % 26))));
        }
        batch.items.push_back(item);
    }
    const dbmodify::CommitResult result = commitModify(batch, nowMs);
    m_lastCommitError = result.ok ? QString() : result.message;
}

dbmodify::CommitResult StandbyPairNode::commitModify(const dbmodify::OnlineModifyBatch &batch,
                                                     qint64 nowMs)
{
    if (!m_modifyStoreReady) {
        return dbmodify::CommitResult::failure(QStringLiteral("改库日志还没从库里装入"));
    }
    dbmodify::CommitResult result;
    bool wakeWorker = false;
    {
        QMutexLocker locker(&m_modifyShared->mutex);
        m_modify.setDbPollState(m_modifyStoreEnabled && !m_options.dbConfig.isEmpty(),
                                m_modifyShared->dbPollGeneration);
        result = m_modify.commit(batch, nowMs, &m_bus, m_options.busName);
        if (result.ok) {
            m_modifyShared->stateRevision += 1;
            wakeWorker = true;
        }
        if (m_modify.takeUrgentDbPollRequest()) {
            m_modifyShared->forceImmediateDbPoll = true;
            wakeWorker = true;
        }
    }
    if (wakeWorker && m_worker) {
        m_worker->wakeModify();
    }
    return result;
}

void StandbyPairNode::publishRole(qint64 nowMs)
{
    const int role
        = m_machine.localRole() == RoleMaster ? rtdb::NodeRoleMaster : rtdb::NodeRoleStandby;
    const quint32 epoch = m_machine.localEpoch();
    if (role == m_publishedRole && epoch == m_publishedEpoch
        && nowMs - m_lastRoleLeaseMs < kHeartbeatPeriodMs) {
        return;
    }
    if (rtdb::RtdbMng::instance().publishNodeRole(
            role, epoch, rtdb::RtdbMng::monotonicNowMs(), true)
        == rtdb::kOk) {
        m_publishedRole = role;
        m_publishedEpoch = epoch;
        m_lastRoleLeaseMs = nowMs;
    }
}

void StandbyPairNode::followRole()
{
    // 断面同步跟着判定结果走：本机为主就开一个新纪元发增量，否则当备机收。
    const int role = static_cast<int>(m_machine.localRole());
    const int syncRole = role == RoleMaster ? RoleMaster : RoleStandby;
    if (syncRole == m_syncRole) {
        return;
    }
    m_syncRole = syncRole;
    if (syncRole == RoleMaster) {
        // 单调递增同步纪元：高 32 位取主备状态机任期号（跨双机翻转严格单调递增），
        // 低 32 位取毫秒时间低位并保证严格大于本机上一次纪元，使备机可可靠拒收旧纪元迟到帧。
        const quint64 term = static_cast<quint64>(qMax<quint32>(1u, m_machine.localEpoch()));
        const quint64 timeLow
            = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch()) & 0xFFFFFFFFull;
        quint64 epoch = (term << 32) | timeLow;
        if (epoch <= m_lastSyncEpoch) {
            epoch = m_lastSyncEpoch + 1u;
        }
        m_lastSyncEpoch = epoch;
        m_sync.becomeMaster(epoch);
    } else {
        m_sync.becomeStandby();
    }
}

void StandbyPairNode::writeStatus(qint64 nowMs)
{
    if (m_options.statusFile.isEmpty()) {
        return;
    }
    // 角色、链路状态或关键进度变化时立即重写，否则每秒刷新一次同步计数。
    const QString key = QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9")
                            .arg(static_cast<int>(m_machine.localRole()))
                            .arg(static_cast<int>(m_machine.peerRole()))
                            .arg(m_card1)
                            .arg(m_card2)
                            .arg(m_machine.switchRecords().size())
                            .arg(m_started ? 1 : 0)
                            .arg(m_machine.localEpoch())
                            .arg(m_peerLinkBidirectional ? 1 : 0)
                            .arg(m_witnessReachable ? 1 : 0)
                          + QStringLiteral(" %1 %2 %3 %4 %5 %6 %7 %8 %9")
                                .arg(m_eventStats.localMax[0])
                                .arg(m_eventStats.acksApplied)
                                .arg(m_relay.stats().holdChanges)
                                .arg(m_modifyPersistedVersion)
                                .arg(m_modify.stats().version)
                                .arg(m_modify.stats().peerVersion)
                                .arg(m_modify.stats().checkedVersion)
                                .arg(m_modify.stats().channelEqual)
                                .arg(m_modify.stats().applyErrors)
                          + QStringLiteral(" %1 %2")
                                .arg(m_modify.stats().resetsSent)
                                .arg(m_modify.stats().resetsApplied);
    if (key == m_lastStatusKey && nowMs - m_lastStatusMs < kStatusPeriodMs) {
        return;
    }
    m_lastStatusKey = key;
    m_lastStatusMs = nowMs;
    // 只读状态：启动器与人机读这个文件，节点只写不读。
    QJsonObject status;
    status[QStringLiteral("name")] = m_options.nodeName;
    status[QStringLiteral("role")] = static_cast<int>(m_machine.localRole());
    status[QStringLiteral("peerRole")] = static_cast<int>(m_machine.peerRole());
    status[QStringLiteral("epoch")] = static_cast<qint64>(m_machine.localEpoch());
    status[QStringLiteral("bidirectional")] = m_peerLinkBidirectional;
    status[QStringLiteral("witnessReachable")] = m_witnessReachable;
    status[QStringLiteral("dualMasterConflict")] = m_machine.dualMasterConflictDetected();
    status[QStringLiteral("localCard1")] = m_card1;
    status[QStringLiteral("localCard2")] = m_card2;
    status[QStringLiteral("switches")] = m_machine.switchRecords().size();
    status[QStringLiteral("started")] = m_started;
    status[QStringLiteral("hostSlaveProp")] = m_options.hostSlaveProp;
    status[QStringLiteral("nodeInfoWrites")] = m_nodeInfoWrites;
    status[QStringLiteral("nodeInfoFailures")] = m_nodeInfoFailures;
    // 断面同步计数（64 位计数按字符串写，JSON 的数值是双精度）。
    const ImageSyncStats &sync = m_sync.stats();
    QJsonObject syncObject;
    syncObject[QStringLiteral("epoch")] = QString::number(sync.epoch);
    syncObject[QStringLiteral("framesSent")] = QString::number(sync.framesSent);
    syncObject[QStringLiteral("bytesSent")] = QString::number(sync.bytesSent);
    syncObject[QStringLiteral("deltaRecords")] = QString::number(sync.deltaRecords);
    syncObject[QStringLiteral("checkFrames")] = QString::number(sync.checkFrames);
    syncObject[QStringLiteral("resentFrames")] = QString::number(sync.resentFrames);
    syncObject[QStringLiteral("fullPasses")] = QString::number(sync.fullPasses);
    syncObject[QStringLiteral("ackedSeq")] = QString::number(sync.ackedSeq);
    syncObject[QStringLiteral("framesApplied")] = QString::number(sync.framesApplied);
    syncObject[QStringLiteral("recordsApplied")] = QString::number(sync.recordsApplied);
    syncObject[QStringLiteral("duplicateFrames")] = QString::number(sync.duplicateFrames);
    syncObject[QStringLiteral("gapRequests")] = QString::number(sync.gapRequests);
    syncObject[QStringLiteral("jumps")] = QString::number(sync.jumps);
    syncObject[QStringLiteral("corrections")] = QString::number(sync.corrections);
    syncObject[QStringLiteral("appliedSeq")] = QString::number(sync.appliedSeq);
    syncObject[QStringLiteral("epochsSeen")] = QString::number(sync.epochsSeen);
    syncObject[QStringLiteral("scans")] = QString::number(sync.scans);
    syncObject[QStringLiteral("scanTotalUs")] = QString::number(sync.scanTotalUs);
    syncObject[QStringLiteral("scanMaxUs")] = QString::number(sync.scanMaxUs);
    const netbus::LinkCounters a = m_bus.linkCounters(netbus::kBusTcp, netbus::kNetA);
    const netbus::LinkCounters b = m_bus.linkCounters(netbus::kBusTcp, netbus::kNetB);
    syncObject[QStringLiteral("busReceivedA")] = QString::number(a.received);
    syncObject[QStringLiteral("busReceivedB")] = QString::number(b.received);
    syncObject[QStringLiteral("busDuplicatesA")] = QString::number(a.duplicates);
    syncObject[QStringLiteral("busDuplicatesB")] = QString::number(b.duplicates);
    status[QStringLiteral("sync")] = syncObject;
    const ModifySyncStats &modify = m_modify.stats();
    QJsonObject modifyObject;
    modifyObject[QStringLiteral("version")] = QString::number(modify.version);
    modifyObject[QStringLiteral("peerVersion")] = QString::number(modify.peerVersion);
    modifyObject[QStringLiteral("commits")] = QString::number(modify.commits);
    modifyObject[QStringLiteral("snapshotsSent")] = QString::number(modify.snapshotsSent);
    modifyObject[QStringLiteral("chunksSent")] = QString::number(modify.chunksSent);
    modifyObject[QStringLiteral("bytesSent")] = QString::number(modify.bytesSent);
    modifyObject[QStringLiteral("snapshotsApplied")] = QString::number(modify.snapshotsApplied);
    modifyObject[QStringLiteral("versionsApplied")] = QString::number(modify.versionsApplied);
    modifyObject[QStringLiteral("resetsSent")] = QString::number(modify.resetsSent);
    modifyObject[QStringLiteral("resetsApplied")] = QString::number(modify.resetsApplied);
    modifyObject[QStringLiteral("applyErrors")] = QString::number(modify.applyErrors);
    modifyObject[QStringLiteral("checks")] = QString::number(modify.checks);
    modifyObject[QStringLiteral("checkedVersion")] = QString::number(modify.checkedVersion);
    modifyObject[QStringLiteral("channelEqual")] = modify.channelEqual;
    modifyObject[QStringLiteral("rolesReason")] = modify.rolesReason;
    modifyObject[QStringLiteral("lastError")] = modify.lastError;
    modifyObject[QStringLiteral("lastCommitError")] = m_lastCommitError;
    modifyObject[QStringLiteral("storeEnabled")] = m_modifyStoreEnabled;
    modifyObject[QStringLiteral("storeReady")] = m_modifyStoreReady;
    modifyObject[QStringLiteral("loadedVersion")] = QString::number(m_modifyLoadedVersion);
    modifyObject[QStringLiteral("persistedVersion")] = QString::number(m_modifyPersistedVersion);
    modifyObject[QStringLiteral("storeWrites")] = m_modifyStoreWrites;
    modifyObject[QStringLiteral("storeRuntimeLoads")] = m_modifyStoreRuntimeLoads;
    modifyObject[QStringLiteral("storeFailures")] = m_modifyStoreFailures;
    modifyObject[QStringLiteral("storeLastFlushUs")] = QString::number(m_modifyStoreLastFlushUs);
    modifyObject[QStringLiteral("storeError")] = m_modifyStoreError;
    status[QStringLiteral("modify")] = modifyObject;
    QJsonObject eventsObject;
    QJsonArray localMax;
    QJsonArray peerMax;
    for (int t = 0; t < kEventTableCount; ++t) {
        localMax.append(QString::number(m_eventStats.localMax[t]));
        peerMax.append(QString::number(m_eventStats.peerMax[t]));
    }
    eventsObject[QStringLiteral("localMax")] = localMax;
    eventsObject[QStringLiteral("peerMax")] = peerMax;
    eventsObject[QStringLiteral("rowsSent")] = QString::number(m_eventStats.rowsSent);
    eventsObject[QStringLiteral("rowsInserted")] = QString::number(m_eventStats.rowsInserted);
    eventsObject[QStringLiteral("rowsSkipped")] = QString::number(m_eventStats.rowsSkipped);
    eventsObject[QStringLiteral("acksApplied")] = QString::number(m_eventStats.acksApplied);
    eventsObject[QStringLiteral("failures")] = QString::number(m_eventStats.failures);
    eventsObject[QStringLiteral("lastError")] = m_eventStats.lastError;
    status[QStringLiteral("events")] = eventsObject;
    QJsonObject signsObject;
    signsObject[QStringLiteral("localMaxHis")] = QString::number(m_signStats.localMaxHis);
    signsObject[QStringLiteral("peerMaxHis")] = QString::number(m_signStats.peerMaxHis);
    signsObject[QStringLiteral("localMaxData")] = QString::number(m_signStats.localMaxData);
    signsObject[QStringLiteral("peerMaxData")] = QString::number(m_signStats.peerMaxData);
    signsObject[QStringLiteral("modelsApplied")] = QString::number(m_signStats.modelsApplied);
    signsObject[QStringLiteral("historyInserted")] = QString::number(m_signStats.historyInserted);
    signsObject[QStringLiteral("historyClosed")] = QString::number(m_signStats.historyClosed);
    signsObject[QStringLiteral("signDataInserted")] = QString::number(m_signStats.signDataInserted);
    signsObject[QStringLiteral("signDataClosed")] = QString::number(m_signStats.signDataClosed);
    signsObject[QStringLiteral("failures")] = QString::number(m_signStats.failures);
    signsObject[QStringLiteral("lastError")] = m_signStats.lastError;
    status[QStringLiteral("signs")] = signsObject;
    const StateRelayStats &relay = m_relay.stats();
    QJsonObject relayObject;
    relayObject[QStringLiteral("acksForwarded")] = QString::number(relay.acksForwarded);
    relayObject[QStringLiteral("commandsForwarded")] = QString::number(relay.commandsForwarded);
    relayObject[QStringLiteral("manualForwarded")] = QString::number(relay.manualForwarded);
    relayObject[QStringLiteral("requestsInjected")] = QString::number(relay.requestsInjected);
    relayObject[QStringLiteral("holdListsSent")] = QString::number(relay.holdListsSent);
    relayObject[QStringLiteral("holdChanges")] = QString::number(relay.holdChanges);
    relayObject[QStringLiteral("resultsRelayed")] = QString::number(relay.resultsRelayed);
    relayObject[QStringLiteral("resultsInjected")] = QString::number(relay.resultsInjected);
    status[QStringLiteral("relay")] = relayObject;
    status[QStringLiteral("rolesResolved")] = m_rolesResolved;
    QSaveFile file(m_options.statusFile);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(status).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void StandbyPairNode::stopOnSignals()
{
    std::signal(SIGINT, onStopSignal);
    std::signal(SIGTERM, onStopSignal);
#ifdef SIGBREAK
    // Windows：arp_launcher 停进程发的是 CTRL_BREAK_EVENT，C 运行库把它转成 SIGBREAK。
    std::signal(SIGBREAK, onStopSignal);
#endif
}

int StandbyPairNode::run()
{
    const QString localTrim = m_options.nodeName.trimmed();
    const QString peerTrim = m_options.peerName.trimmed();
    if (!localTrim.isEmpty() && !peerTrim.isEmpty() && localTrim == peerTrim) {
        std::fprintf(stderr,
                     "%s: local nodeName and peerName are identical (%s), refusing to start "
                     "redundant pair\n",
                     QCoreApplication::applicationName().toUtf8().constData(),
                     localTrim.toUtf8().constData());
        return 2;
    }
    if (!setupRealtime()) {
        std::fprintf(stderr, "%s: cannot create realtime segment\n",
                     QCoreApplication::applicationName().toUtf8().constData());
        return 2;
    }
    setupMachine();
    const bool fromTables = !m_options.analogIds.empty() || !m_options.digitalIds.empty()
                            || !m_options.powerIds.empty();
    const std::vector<qint64> ids = sequentialIds(m_options.points);
    m_sync.setIds(ImageAnalog, fromTables ? m_options.analogIds : ids);
    m_sync.setIds(ImageDigital, fromTables ? m_options.digitalIds : ids);
    m_sync.setIds(ImagePower, fromTables ? m_options.powerIds : ids);
    if (!startNetwork()) {
        std::fprintf(stderr, "%s: cannot open the network planes (ports %d, %d in use?)\n",
                     QCoreApplication::applicationName().toUtf8().constData(), m_options.localPortA,
                     m_options.localPortB);
        return kNodeExitNetworkUnavailable;
    }
    m_worker.reset(new AsyncWorker(m_options, &m_bus, m_modifyShared.get()));
    m_worker->start();

    std::printf("%s name=%s\nARP_READY\n", QCoreApplication::applicationName().toUtf8().constData(),
                m_options.nodeName.toUtf8().constData());
    std::fflush(stdout);

    const qint64 startWaitMs
        = m_options.startWaitMs > 0 ? m_options.startWaitMs : kDefaultStartWaitMs;
    QElapsedTimer clock;
    clock.start();
    while (m_options.runForMs == 0 || clock.elapsed() < m_options.runForMs) {
        const qint64 now = clock.elapsed();
        handleCommands(now);
        if (m_stopRequested || g_stopSignal != 0) {
            break;
        }
        syncWorkerState();
        updateCards();
        if (now - m_lastHeartbeatMs >= kHeartbeatPeriodMs) {
            sendHeartbeat();
            m_lastHeartbeatMs = now;
        }
        receiveMessages(now);
        updateLinkBidirectionality(now);
        m_machine.markHeartbeat(MachineSideLocal, now);
        if (!m_started && (m_peerSeen || now >= startWaitMs)) {
            m_machine.start(now);
            m_started = true;
        }
        if (m_started) {
            m_machine.tick(now);
        }
        followRole();
        publishRole(now);
        updateModifyRoles(now);
        if (m_modifyStoreReady) {
            bool wakeWorker = false;
            {
                QMutexLocker locker(&m_modifyShared->mutex);
                m_modify.setDbPollState(m_modifyStoreEnabled && !m_options.dbConfig.isEmpty(),
                                        m_modifyShared->dbPollGeneration);
                m_modify.tick(now, &m_bus, m_options.busName);
                if (m_modify.takeUrgentDbPollRequest()) {
                    m_modifyShared->forceImmediateDbPoll = true;
                    wakeWorker = true;
                }
            }
            if (wakeWorker && m_worker) {
                m_worker->wakeModify();
            }
        }
        m_relay.tick(now, m_rolesResolved, m_localPrimary, &m_bus, m_options.busName);
        enqueueNodeInfo(now);
        if (m_syncRole == RoleMaster) {
            m_sync.masterTick(now, &m_bus, m_options.busName);
        } else {
            m_sync.standbyTick(now, &m_bus, m_options.busName);
        }
        writeStatus(now);
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }
    if (m_worker) {
        m_worker->requestStop();
        m_worker->wait(5000);
        m_worker.reset();
    }
    // 节点正常退出：双机部署下必须 fail-safe 退回备机并清空租约，严禁写回 NodeRoleUnknown 误触发采集/SCADA 单机上岗。
    rtdb::RtdbMng::instance().publishNodeRole(rtdb::NodeRoleStandby, m_machine.localEpoch(), 0,
                                              true);
    return 0;
}

}  // namespace standby
}  // namespace arp
