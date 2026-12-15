#ifndef ARP_STANDBY_NODE_CONFIG_H
#define ARP_STANDBY_NODE_CONFIG_H

#include "standby_pair_node.h"

#include <QString>

namespace arp {
namespace db {
class Database;
}

namespace standby {

/* 产品程序 arp_standby 从配置库装节点参数（现场的地址、站名不进仓库和配置样例）：
 * - 本机与对端：RTNODEINFO 按 NODENAME 找。对端不给时取与本机 NODETYPE 相同的另一行，
 *   找不到或不止一行时报错，要求用 --peer-name 指定。
 * - 地址：NODEIP1 是 A 网、NODEIP2 是 B 网（待现场确认）；
 *   两台都配了 NODEIP2 才走双网，否则只走 A 网。
 * - 主备偏好：两行的 HOSTSLAVEPROP；主机偏好的节点名：SYSINFOTABLE 第一行的 DEFAULTMAINSERVER。
 * - 断面同步的点号：RTANALOG.YCSIGNALID、RTDIGITAL.YXSIGNALID、RTPOWER.YMSIGNALID 全部。
 * 失败时 error 写给维护人员看的原因（不含口令）。 */
bool loadNodeConfig(arp::db::Database &db, const QString &nodeName, const QString &peerName,
                    PairNodeOptions *options, QString *error);
// 按表重装断面同步点号集合（changedTables 为空时全量重读 RTANALOG/RTDIGITAL/RTPOWER，非空时仅重读受影响表）。
bool loadPointTableIds(arp::db::Database &db, const QStringList &changedTables,
                       std::vector<qint64> *analogIds, std::vector<qint64> *digitalIds,
                       std::vector<qint64> *powerIds, QString *error);
// 本地节点配置缓存（不含口令）：启动连库成功时落盘，库临时不可达时回退装载，避免 arp_standby 直接退出。
bool saveNodeConfigCache(const QString &cachePath, const PairNodeOptions &options, QString *error);
bool loadNodeConfigCache(const QString &cachePath, PairNodeOptions *options, QString *error);

} // namespace standby
} // namespace arp

#endif
