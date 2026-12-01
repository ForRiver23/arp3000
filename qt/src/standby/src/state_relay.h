#ifndef ARP_STANDBY_STATE_RELAY_H
#define ARP_STANDBY_STATE_RELAY_H

// 双机之间转发人机请求、同步人工状态（经主备节点的 netbus，报文正文第一个字节 'F'）：
//   备机：用只读游标读本机实时库的确认、命令（遥控请求）、人工命令队列（scada 在备机上只取空不执行），
//         原样转给主机节点（A 确认、C 命令、M 人工命令），主机节点写进本机实时库，主机的 scada 执行。
//         确认在主机写库后，由事件复制的确认对账回到备机库；遥控的 HTOPERATIONLOG 行随事件复制回来。
//         节点自己的命令（controlStep 为 kNodeCommandStep）不转。
//   主机：每 250 毫秒列出本机断面上处于人工状态（置数、封锁）的点，有变化或每 5 秒发一次全表（H），
//         备机按表设本机断面的人工状态（值与品质由断面同步带过来），升主后 scada 据此补记录。
//   主机：用只读游标读本机结果队列里 scada 写的遥控结论（带请求编号的），原样转给备机（R），备机写进本机结果队列：
//         人机连着备机的实时库时也读得到结论（按请求编号对自己的）。刚成为主机时游标从队列末尾开始。
// 转进来的请求记下指纹，角色刚好翻转时不再转回去。只在角色判清（一主一备）时工作；备机刚成为备机时游标
// 从队列末尾开始，只转之后的请求。

#include "arp/netbus/net_bus.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QMap>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace standby {

struct StateRelayStats {
    quint64 acksForwarded = 0;
    quint64 commandsForwarded = 0;
    quint64 manualForwarded = 0;
    quint64 requestsInjected = 0;
    quint64 holdListsSent = 0;
    quint64 holdChanges = 0;
    quint64 resultsRelayed = 0;
    quint64 resultsInjected = 0;
    quint64 expiredCommands = 0;
    quint64 retriedForwards = 0;
    quint64 lost = 0;
};

class StateRelay {
public:
    static const char kPrefix = 'F';

    StateRelay();

    StateRelay(const StateRelay &) = delete;
    StateRelay &operator=(const StateRelay &) = delete;

    static bool isRelayMessage(const QByteArray &payload);

    // 转发遥控命令的最大允许滞后时长（毫秒，缺省 15000ms，与 SYSINFOTABLE.OPERTIMEOUT 一致）。
    void setCommandMaxAgeMs(qint64 maxAgeMs);

    void tick(qint64 nowMs, bool rolesResolved, bool localPrimary, netbus::NetBus *bus,
              const QString &process);
    void handleMessage(const QByteArray &payload);

    const StateRelayStats &stats() const;
    int pendingForwardCount() const;

private:
    struct PendingForward {
        char tag;
        QByteArray body;
        qint64 enqueuedMs;
        bool isCommand;
        rtdb::CommandValue command;

        PendingForward()
            : tag(0)
            , body()
            , enqueuedMs(0)
            , isCommand(false)
            , command(rtdb::CommandValue::empty())
        {
        }
    };

    void ensureCursorsReady();
    void rejectStandbyCommands();
    void writeLocalRefusal(const rtdb::CommandValue &command, const char *reason, bool timedOut);
    void drainRetryQueue(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void enqueueRetry(const PendingForward &item);
    void abortPendingCommands(const char *reason, bool timedOut);
    void forward(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void relayResults(netbus::NetBus *bus, const QString &process);
    void sendHolds(qint64 nowMs, netbus::NetBus *bus, const QString &process);
    void applyHolds(const QByteArray &payload);
    // 备机：把本机断面的人工状态对到主机最近一次给的表。点还没有断面（断面同步还没带到）时设不上，
    // 每 250 毫秒再对一次。
    void reconcileHolds(qint64 nowMs);
    bool send(char tag, const QByteArray &body, netbus::NetBus *bus, const QString &process);
    void remember(const QByteArray &signature);
    bool acceptCommandRequestId(qint64 requestId);

    struct HoldAssembly {
        quint64 generation = 0;
        quint32 total = 0;
        quint32 received = 0;
        bool completed = false;
        QByteArray buffer;
        QMap<quint32, quint32> spans;

        void reset()
        {
            generation = 0;
            total = 0;
            received = 0;
            completed = false;
            buffer.clear();
            spans.clear();
        }
    };

    bool m_rolesResolved;
    bool m_localPrimary;
    bool m_forwarding;
    bool m_cursorsReady;
    rtdb::QueueCursor m_ackCursor;
    rtdb::QueueCursor m_commandCursor;
    rtdb::QueueCursor m_manualCursor;
    // 主机：本机结果队列的游标（转 scada 的结论给备机）；m_relaying 为真表示游标已放到位。
    rtdb::QueueCursor m_resultCursor;
    bool m_relaying;
    // 主机：用人工命令队列游标触发高频扫描，无命令时降频至 5 秒兜底，避免每 250ms 空扫全表槽位。
    rtdb::QueueCursor m_primaryManualCursor;
    bool m_primaryManualCursorReady;
    bool m_holdsDirty;
    bool m_holdsPendingReconcile;
    qint64 m_holdsActiveUntilMs;
    // 主机写进本机队列的转来请求（原始字节），本机变成备机时不再转回去。
    QSet<QByteArray> m_injected;
    QQueue<QByteArray> m_injectedOrder;
    // 主机侧按 requestId 去重转发来的遥控命令，防止跨平面滞后超过去重窗时重复执行同一遥控。
    QSet<qint64> m_seenRequestIds;
    QQueue<qint64> m_seenRequestOrder;
    QByteArray m_lastHolds;
    quint64 m_holdGeneration;
    HoldAssembly m_holdAssembly;
    // 备机收到的主机人工状态表（序列化的），空表示还没收到。
    QByteArray m_wantedHolds;
    qint64 m_lastHoldsMs;
    qint64 m_lastHoldsScanMs;
    qint64 m_commandMaxAgeMs;
    QQueue<PendingForward> m_retryQueue;
    StateRelayStats m_stats;
};

}  // namespace standby
}  // namespace arp

#endif
