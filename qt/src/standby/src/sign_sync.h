#ifndef ARP_STANDBY_SIGN_SYNC_H
#define ARP_STANDBY_SIGN_SYNC_H

// 双机独立库安全标示牌实时同步（CFGSIGNMODEL、HISSIGNDATA、SIGNDATA），经主备节点 netbus TCP 传输。
//
// 报文正文首字节为 'G'，第二字节为消息类别：
//   V 报告：本机 CFGSIGNMODEL 摘要（64 位 FNV-1a）、HISSIGNDATA 最大 ID、SIGNDATA 最大 LOCALID。
//           每 200 ms 报告一次，应用对端变更后立即再报。
//   M 模板：主机（localPrimary）在摘要不一致且本地模板非空时，按批推送 CFGSIGNMODEL（含 BMPIMAGE），
//           备机在事务内按 SIGNID 原子替换写入。
//   H 历史牌行：对称增量（ID 大的一方向小的一方按 ID 升序推送 HISSIGNDATA 新行）。
//               插入前核对目标库同 ID 指纹（MODELID/EQUIPID/CREATEPERSON/CREATETIME）：
//               - 指纹相同且来行已摘牌而本地仍在挂时，顺带收口为已摘牌；
//               - 指纹不同（双主脑裂同号撞车）时，重分配新 ID 保留，绝不静默丢弃任一挂牌。
//   D 画面牌行：对称增量推送 SIGNDATA 新行（同上防脑裂重分配与 NOACTIVE 0->1 收口）。
//   Q 摘牌对账查询：每 250 ms 列出本机仍在挂的 HISSIGNDATA 与 SIGNDATA 行（含指纹，最多 1000 条）发给对端。
//   A 摘牌对账应答：对端返回其中指纹一致且已摘除的行（OVERPERSON/OVERTIME 或 NOACTIVE=1），
//                   本机在事务内原子更新为已摘牌（挂牌生命周期单调从在线走向摘除）。

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/netbus/net_bus.h"

#include <QByteArray>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace standby {

struct SignSyncStats {
    quint64 localModelDigest = 0;
    quint64 peerModelDigest = 0;
    qint64 localMaxHis = 0;
    qint64 peerMaxHis = -1;
    qint64 localMaxData = 0;
    qint64 peerMaxData = -1;
    quint64 modelsApplied = 0;
    quint64 historyInserted = 0;
    quint64 historyClosed = 0;
    quint64 signDataInserted = 0;
    quint64 signDataClosed = 0;
    quint64 messagesSent = 0;
    quint64 bytesSent = 0;
    quint64 appliedOps = 0;
    quint64 failures = 0;
    QString lastError;
};

class SignSync {
public:
    static const char kPrefix = 'G';

    SignSync();

    SignSync(const SignSync &) = delete;
    SignSync &operator=(const SignSync &) = delete;

    void configure(arp::db::Database *db, const QString &iniPath);
    bool enabled() const;

    static bool isSignMessage(const QByteArray &payload);

    void tick(qint64 nowMs, bool rolesResolved, bool localPrimary, netbus::NetBus *bus,
              const QString &process);
    void handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);

    const SignSyncStats &stats() const;

private:
    bool connect(QString *error);
    bool refreshLocalState(qint64 nowMs, QString *error);
    bool refreshTailDigests(QString *error);
    void report(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void sendModels(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void applyModels(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                     const QString &process);
    void sendHisRows(qint64 afterId, bool forceTail, qint64 nowMs, netbus::NetBus *bus,
                     const QString &process);
    void applyHisRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                      const QString &process);
    void sendDataRows(qint64 afterId, bool forceTail, qint64 nowMs, netbus::NetBus *bus,
                      const QString &process);
    void applyDataRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);
    void sendActiveQuery(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void answerActiveQuery(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                           const QString &process);
    void applyClosures(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);
    bool send(const QByteArray &payload, netbus::NetBus *bus, const QString &process);
    void fail(const QString &error, qint64 nowMs);

    arp::db::Database *m_db;
    arp::db::SqlDialect m_dialect;
    QString m_iniPath;
    bool m_enabled;
    bool m_rolesResolved;
    bool m_localPrimary;
    qint64 m_lastReportMs;
    qint64 m_lastQueryMs;
    qint64 m_retryAfterMs;
    bool m_reportNow;
    quint64 m_lastSentModelDigest;
    qint64 m_lastSentModelMs;
    qint64 m_lastSentHisAfter;
    qint64 m_lastSentHisMs;
    qint64 m_lastSentDataAfter;
    qint64 m_lastSentDataMs;
    quint64 m_localHisTailDigest;
    qint64 m_localHisTailAfterId;
    quint64 m_localDataTailDigest;
    qint64 m_localDataTailAfterId;
    qint64 m_cachedDigestMaxHis;
    qint64 m_cachedDigestMaxData;
    qint64 m_lastDigestRefreshMs;
    quint64 m_peerHisTailDigest;
    quint64 m_peerDataTailDigest;
    bool m_hasPeerTailDigests;
    qint64 m_lastTailHisSentMs;
    qint64 m_lastTailDataSentMs;
    qint64 m_activeHisCursorId;
    qint64 m_activeDataCursorId;
    SignSyncStats m_stats;
};

}  // namespace standby
}  // namespace arp

#endif
