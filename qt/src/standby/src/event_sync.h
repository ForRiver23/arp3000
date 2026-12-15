#ifndef ARP_STANDBY_EVENT_SYNC_H
#define ARP_STANDBY_EVENT_SYNC_H

// 双机事件复制：scada/agvc 写进本机库的事件行（HTCOSLOG、HTSOELOG、HTBREAKLIMITLOG、HTOPERATIONLOG、
// HTVQCLOG，REMOTEID = 0 的本站事件）经主备节点的 netbus 复制到对端库，确认状态（HTCOSLOG.FLAGACK、ACKPERSON）两边对齐。
//
// 报文（正文第一个字节 'E'）：
//   报告 V：本机库里五张表各自的最大 LOCALID。每 100 毫秒一次，应用了对端的行后立即再发。
//   行   R：一张表里 LOCALID 大于对端报告值的行，按 LOCALID 升序，一条报文约 48 KB，一次最多 4 条。
//   查询 Q：本机库里未确认的变位行的 LOCALID（最多 1000 个，取最新的），每秒一次。
//   回答 A：对端问到的行里本机已经确认的，带 ACKPERSON。
// 谁发给谁：角色判清（一主一备，dbsync::resolveNodeRoles，与改库同步相同）时，LOCALID 大的一方把行发给小的一方。
// 平时是主机发给备机；备机升主后新产生的事件、原主机恢复后再发回去。插入前先查目标库里这段 LOCALID 已有的行，
// 已有的跳过（两个节点共用一个库、重发、两边各自编过同号的行）。一批行在一个 arp_db 事务里。
// 确认只增不减：任一边确认过的行，另一边也写成已确认（取对端的确认人）。
//
// 值按驱动读出的文本原样写回（与 scada 写库相同的 DATETIME 文本约定），两个节点要用同一种库。
// 角色判不清（双主、对端不在）时不复制；双主期间两边各自编了同号的行时，各自保留自己的（插入前已有就跳过）。

#include "arp/db/database.h"
#include "arp/db/sql_dialect.h"
#include "arp/netbus/net_bus.h"

#include <QByteArray>
#include <QString>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace standby {

const int kEventTableCount = 5;

struct EventSyncStats {
    // 本机库里五张表的最大 LOCALID，与对端最近一次报告的值（-1 表示还没收到）。
    qint64 localMax[kEventTableCount] = {0, 0, 0, 0, 0};
    qint64 peerMax[kEventTableCount] = {-1, -1, -1, -1, -1};
    quint64 rowsSent = 0;
    quint64 rowsInserted = 0;
    quint64 rowsSkipped = 0;
    quint64 messagesSent = 0;
    quint64 bytesSent = 0;
    quint64 acksApplied = 0;
    quint64 failures = 0;
    QString lastError;
};

class EventSync {
public:
    static const char kPrefix = 'E';

    EventSync();

    EventSync(const EventSync &) = delete;
    EventSync &operator=(const EventSync &) = delete;

    // db 是节点持有的连接（与 RTNODEINFO 写回、改库日志落库共用）；iniPath 为空时不复制。
    void configure(arp::db::Database *db, const QString &iniPath);
    bool enabled() const;

    static bool isEventMessage(const QByteArray &payload);

    // 每轮调用：rolesResolved 表示一主一备都判清了。
    void tick(qint64 nowMs, bool rolesResolved, netbus::NetBus *bus, const QString &process);
    void handleMessage(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);

    const EventSyncStats &stats() const;

private:
    bool connect(QString *error);
    bool readMax(qint64 nowMs, QString *error);
    bool refreshTailDigest(int table, QString *error);
    void report(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void sendRows(int table, qint64 afterId, bool forceTail, qint64 nowMs, netbus::NetBus *bus,
                  const QString &process);
    void applyRows(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                   const QString &process);
    void sendUnacked(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void answerUnacked(const QByteArray &payload, qint64 nowMs, netbus::NetBus *bus,
                       const QString &process);
    void applyAcks(const QByteArray &payload, qint64 nowMs);
    bool send(const QByteArray &payload, netbus::NetBus *bus, const QString &process);
    void fail(const QString &error, qint64 nowMs);

    arp::db::Database *m_db;
    arp::db::SqlDialect m_dialect;
    QString m_iniPath;
    bool m_enabled;
    bool m_rolesResolved;
    qint64 m_lastReportMs;
    qint64 m_lastQueryMs;
    qint64 m_retryAfterMs;
    bool m_reportNow;
    // 同一张表、同一个起点的行短时间内只发一次：对端的周期报告可能在上一批还在路上时又到。
    qint64 m_lastSentAfter[kEventTableCount];
    qint64 m_lastSentMs[kEventTableCount];
    quint64 m_localTailDigest[kEventTableCount];
    qint64 m_localTailAfterId[kEventTableCount];
    qint64 m_cachedDigestMax[kEventTableCount];
    qint64 m_lastDigestRefreshMs;
    quint64 m_peerTailDigest[kEventTableCount];
    bool m_hasPeerTailDigest;
    qint64 m_lastTailSentMs[kEventTableCount];
    qint64 m_unackedCursorId;
    EventSyncStats m_stats;
};

}  // namespace standby
}  // namespace arp

#endif
