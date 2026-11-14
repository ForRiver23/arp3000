#ifndef ARP_STANDBY_NODE_INFO_WRITER_H
#define ARP_STANDBY_NODE_INFO_WRITER_H

// 主备判定结果写回 RTNODEINFO（经 arp_db，参数绑定）。只写已有列：
//   MAINSLAVESTATUS（判定出的运行主备，取值见 arp/standby/column_values.h）、NODESTATUS、
//   CARD1STATUS、CARD2STATUS。按 NODENAME 找行，不新增行。
// 本机与对端两行都写：两台机器各用各的库时，每个库都要有完整的两行；共用一个库时两边写的值
// 稳定后相同，切换过程中以后写的为准。值没变不写；写失败时隔一秒重连再写，不阻塞主备判定。

#include "arp/db/database.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace standby {

struct NodeInfoState {
    int mainSlaveStatus = 0;
    int nodeStatus = 0;
    int card1Status = 0;
    int card2Status = 0;

    bool operator==(const NodeInfoState &other) const
    {
        return mainSlaveStatus == other.mainSlaveStatus && nodeStatus == other.nodeStatus
            && card1Status == other.card1Status && card2Status == other.card2Status;
    }
};

class NodeInfoWriter {
public:
    NodeInfoWriter();

    // iniPath 为空时不写库（只写状态文件的部署）。连接 db 由节点持有，与改库日志落库共用一条：
    // 同一进程里两个 arp::db::Database 同时连 SQLite 时，驱动给的连接名相同，后开的会顶掉先开的。
    bool open(arp::db::Database *db, const QString &iniPath, QString *error);
    bool enabled() const;

    // 有变化时写两行。返回这次是否写成（没变化也返回真）。
    bool update(const QString &localName, const NodeInfoState &local, const QString &peerName,
                const NodeInfoState &peer, qint64 nowMs);

    int writes() const;
    int failures() const;

private:
    bool writeRow(const QString &name, const NodeInfoState &state, QString *error);

    QString m_iniPath;
    arp::db::Database *m_db;
    bool m_enabled;
    bool m_written;
    NodeInfoState m_lastLocal;
    NodeInfoState m_lastPeer;
    qint64 m_retryAfterMs;
    int m_writes;
    int m_failures;
};

}  // namespace standby
}  // namespace arp

#endif
