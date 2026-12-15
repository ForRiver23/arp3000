#ifndef ARP_STANDBY_MODIFY_SYNC_H
#define ARP_STANDBY_MODIFY_SYNC_H

// 双机改库同步：dbmodify 的在线改库日志（按 UPDATEDBVERSION 连续编号）经主备节点的 netbus 追平，
// 追平后用 dbsync 的版本通道（DBMODIFYVERSION、CFGMODIFYINDEXLOG）核对两边一致。
//
// 报文（正文第一个字节 'M'，第二个字节是种类）：
//   版本报告 V：本机当前 UPDATEDBVERSION。两个节点每秒发一次，版本变了立即再发。
//   增量块   S：dbmodify 的 syncAfter(对端版本) 序列化后切块。一次只带一段连续版本
//              （约 200 KB 封顶，单个版本再大也整段带上），对端应用完立即报告新版本，
//              主机接着发下一段。
//   重建块   R：主机权威全量快照（sinceVersion == 0），用于备机版本领先主机或同版本内容分叉时，
//              在备机调用 resetToSnapshot() 强制覆写恢复一致。
//   重建请求 F：备机在版本通道核对不一致或增量应用冲突时向主机请求全量重建快照 R。
//   核对请求 C：备机追平到某个版本后请求一次主机的版本通道全量。
//   通道块   K：主机的 DBMODIFYVERSION 行与全部 CFGMODIFYINDEXLOG 行，序列化后切块。
// 块报文带「总长、偏移」，接收端按偏移拼回；A、B 两份由 netbus 去重，重复的块按偏移忽略。
//
// 谁发给谁（主机唯一权威）：角色经 dbsync 的 resolveNodeRoles 判定为一主一备时，只能由主机驱动备机同步。
// 严禁备机反向覆盖主机：备机落后时主机下发增量 S；备机版本领先主机或同版本内容分叉时，主机强制下发
// 全量重建快照 R 覆盖备机；主机收到任何对端快照/重建块一律忽略。角色判不清（双主、对端不在、未定）时不同步。
// 核对只由备机发起，比较用 dbsync 的 versionChannelsEqual；不一致时清除 checkedVersion 并持续请求重建，
// 直到 resetToSnapshot() 恢复一致后核对通过。
//
// 提交只在主机上做，不受对端落后或孤立备机虚高版本阻塞。

#include "arp/dbmodify/rows.h"
#include "arp/dbsync/records.h"

#include <QByteArray>
#include <QMap>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace dbmodify {
class ModifyServer;
}
namespace netbus {
class NetBus;
}

namespace standby {

// 改库同步计数与核对结果，写进节点的只读状态文件。
struct ModifySyncStats {
    qint64 version = 0;
    // 对端最近一次报告的版本，-1 表示还没收到。
    qint64 peerVersion = -1;
    quint64 commits = 0;
    quint64 snapshotsSent = 0;
    quint64 chunksSent = 0;
    quint64 bytesSent = 0;
    quint64 snapshotsApplied = 0;
    quint64 versionsApplied = 0;
    quint64 resetsSent = 0;
    quint64 resetsApplied = 0;
    quint64 applyErrors = 0;
    quint64 checks = 0;
    // 最近一次核对时两边所在的版本；-1 表示还没核对过。
    qint64 checkedVersion = -1;
    // 最近一次核对的结果：-1 未核对，0 不一致，1 一致。
    int channelEqual = -1;
    // 角色判不清时 resolveNodeRoles 给的原因，判得清时为空。
    QString rolesReason;
    QString lastError;
};

class ModifySync {
public:
    static const char kPrefix = 'M';

    explicit ModifySync(dbmodify::ModifyServer *server);

    ModifySync(const ModifySync &) = delete;
    ModifySync &operator=(const ModifySync &) = delete;

    static bool isModifyMessage(const QByteArray &payload);

    // 每轮由节点给出两边的角色记录（本机与对端各一条，MAINSLAVESTATUS 取主备判定的结果，
    // 与写回 RTNODEINFO 的值相同）和本机的 NODEID。
    void setRoles(const QVector<dbsync::NodeRoleRecord> &nodes, qint64 localNodeId);

    // 每轮调用：到周期就报告版本。
    void tick(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);

    // 在线改库提交。不是主机时拒绝。成功后立即报告新版本并向备机推送。
    dbmodify::CommitResult commit(const dbmodify::OnlineModifyBatch &batch, qint64 nowMs,
                                  netbus::NetBus *bus, const QString &process);

    const ModifySyncStats &stats() const;
    // 备机每次成功执行 resetToSnapshot() 时递增，供宿主触发本地数据库全量重写。
    quint64 resetGeneration() const;
    // 同步后台数据库轮询启用态与已完成轮询代次：当主机接库且遇对端超前版本或重建请求时，
    // 先请求一次无节流读库确认共享中心库是否已有新版本，确认后再决定是否下发重建块 R。
    void setDbPollState(bool storeEnabled, quint64 completedPollGen);
    bool takeUrgentDbPollRequest();

    // 把 dbmodify 的日志转成 dbsync 的版本通道（DBMODIFYVERSION 一行与全部 CFGMODIFYINDEXLOG 行）。
    static dbsync::VersionChannelSnapshot channelOf(const dbmodify::VersionSyncSnapshot &all);
    // 序列化与反序列化（QDataStream，版本固定）。反序列化失败返回假。
    static QByteArray encodeSnapshot(const dbmodify::VersionSyncSnapshot &snapshot);
    static bool decodeSnapshot(const QByteArray &bytes, dbmodify::VersionSyncSnapshot *snapshot);
    // 只保留 sinceVersion 之后连续的若干个版本，估算大小不超过 budgetBytes（至少一个版本）。
    static dbmodify::VersionSyncSnapshot limitSnapshot(const dbmodify::VersionSyncSnapshot &full,
                                                       int budgetBytes);

private:
    // 正在拼的一段块报文。spans 记录已收区间 [offset, offset + len)，防止重叠块误判拼完。
    struct Assembly {
        qint64 keyA = -1;
        qint64 keyB = -1;
        int total = -1;
        int received = 0;
        QByteArray data;
        QMap<int, int> spans;
    };

    void report(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void onPeerVersion(qint64 peerVersion, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);
    void sendSnapshot(qint64 sinceVersion, qint64 nowMs, netbus::NetBus *bus,
                      const QString &process);
    void sendResetSnapshot(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void requestResetAfterDbPoll(bool forceReset, qint64 nowMs, netbus::NetBus *bus,
                                 const QString &process);
    void requestReset(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void sendChannel(qint64 version, netbus::NetBus *bus, const QString &process);
    void sendChunks(char kind, qint64 keyA, qint64 keyB, const QByteArray &bytes,
                    netbus::NetBus *bus, const QString &process);
    bool send(const QByteArray &payload, netbus::NetBus *bus, const QString &process);
    // 收到一块，拼完整时返回真并给出整段。
    static bool collect(Assembly *assembly, qint64 keyA, qint64 keyB, int total, int offset,
                        const QByteArray &piece, QByteArray *whole);
    void applySnapshot(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);
    void applyResetSnapshot(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                            const QString &process);
    void checkChannel(const QByteArray &bytes, qint64 nowMs, netbus::NetBus *bus,
                      const QString &process);
    void maybeRequestCheck(qint64 nowMs, netbus::NetBus *bus, const QString &process);

    dbmodify::ModifyServer *m_server;
    ModifySyncStats m_stats;
    // 角色判得清（一主一备）、本机是判定出的主、本机的运行状态是主（提交用，对端不在时也成立）。
    bool m_rolesResolved;
    bool m_localPrimary;
    bool m_localMaster;
    qint64 m_lastReportMs;
    qint64 m_reportedVersion;
    // 同一个起点的增量短时间内只发一次：对端的周期报告可能在上一段还在路上时又到。
    qint64 m_lastSentSince;
    qint64 m_lastSentTarget;
    qint64 m_lastSentMs;
    qint64 m_lastResetSentVersion;
    qint64 m_lastResetSentMs;
    qint64 m_lastResetRequestMs;
    qint64 m_lastCheckRequestMs;
    qint64 m_lastCheckRequestVersion;
    bool m_divergencePending;
    quint64 m_resetGeneration;
    bool m_dbStoreEnabled;
    quint64 m_completedDbPollGen;
    bool m_urgentDbPollRequested;
    bool m_pendingResetAfterPoll;
    bool m_pendingResetForce;
    quint64 m_pendingResetBaselineGen;
    Assembly m_snapshotIn;
    Assembly m_resetIn;
    Assembly m_channelIn;
};

}  // namespace standby
}  // namespace arp

#endif
