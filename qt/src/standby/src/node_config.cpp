#include "node_config.h"

#include "arp/db/database.h"

#include <QList>
#include <QStringList>

namespace arp {
namespace standby {

namespace {

/* RTNODEINFO 里与主备有关的列。 */
struct NodeRow {
    QString name;
    QString addressA;
    QString addressB;
    qint64 hostSlaveProp = 0;
    qint64 nodeType = 0;
};

QString textOf(const DbValue &value) { return value.isNull() ? QString() : value.text().trimmed(); }

qint64 numberOf(const DbValue &value) { return value.isNull() ? 0 : value.toInteger(); }

bool readNodes(arp::db::Database &db, QList<NodeRow> *nodes, QString *error)
{
    QList<DbRow> rows;
    if (!db.queryRows(
            QStringLiteral("SELECT \"NODENAME\", \"NODEIP1\", \"NODEIP2\", \"HOSTSLAVEPROP\", "
                           "\"NODETYPE\" FROM \"RTNODEINFO\" ORDER BY \"NODEID\""),
            QList<DbParam>(), &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() < 5) {
            continue;
        }
        NodeRow node;
        node.name = textOf(rows.at(i).at(0));
        node.addressA = textOf(rows.at(i).at(1));
        node.addressB = textOf(rows.at(i).at(2));
        node.hostSlaveProp = numberOf(rows.at(i).at(3));
        node.nodeType = numberOf(rows.at(i).at(4));
        nodes->append(node);
    }
    return true;
}

bool readIds(arp::db::Database &db, const QString &sql, std::vector<qint64> *ids, QString *error)
{
    QList<DbRow> rows;
    if (!db.queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    ids->clear();
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).isEmpty() && !rows.at(i).at(0).isNull()) {
            ids->push_back(rows.at(i).at(0).toInteger());
        }
    }
    return true;
}

} // namespace

bool loadNodeConfig(arp::db::Database &db, const QString &nodeName, const QString &peerName,
                    PairNodeOptions *options, QString *error)
{
    QList<NodeRow> nodes;
    if (!readNodes(db, &nodes, error)) {
        return false;
    }
    int local = -1;
    for (int i = 0; i < nodes.size(); ++i) {
        if (nodes.at(i).name == nodeName.trimmed()) {
            local = i;
        }
    }
    if (local < 0) {
        *error = QStringLiteral("配置库的节点表里没有本机节点「%1」").arg(nodeName);
        return false;
    }
    int peer = -1;
    if (!peerName.trimmed().isEmpty()) {
        for (int i = 0; i < nodes.size(); ++i) {
            if (i != local && nodes.at(i).name == peerName.trimmed()) {
                peer = i;
            }
        }
        if (peer < 0) {
            *error = QStringLiteral("配置库的节点表里没有对端节点「%1」").arg(peerName);
            return false;
        }
    } else {
        QStringList candidates;
        for (int i = 0; i < nodes.size(); ++i) {
            if (i != local && nodes.at(i).nodeType == nodes.at(local).nodeType) {
                peer = i;
                candidates << nodes.at(i).name;
            }
        }
        if (candidates.size() != 1) {
            *error =
                candidates.isEmpty()
                    ? QStringLiteral("配置库的节点表里找不到与「%1」同类型的对端节点").arg(nodeName)
                    : QStringLiteral("同类型的对端节点不止一个（%1），请用 --peer-name 指定")
                          .arg(candidates.join(QStringLiteral("、")));
            return false;
        }
    }
    const NodeRow &self = nodes.at(local);
    const NodeRow &other = nodes.at(peer);
    if (self.addressA.isEmpty() || other.addressA.isEmpty()) {
        *error = QStringLiteral("节点「%1」没有配 A 网地址")
                     .arg(self.addressA.isEmpty() ? self.name : other.name);
        return false;
    }
    options->nodeName = self.name;
    options->peerName = other.name;
    options->hostSlaveProp = static_cast<int>(self.hostSlaveProp);
    options->peerHostSlaveProp = static_cast<int>(other.hostSlaveProp);
    options->localAddressA = self.addressA;
    options->peerAddressA = other.addressA;
    options->planeB = !self.addressB.isEmpty() && !other.addressB.isEmpty();
    options->localAddressB = options->planeB ? self.addressB : QString();
    options->peerAddressB = options->planeB ? other.addressB : QString();

    QList<DbRow> sys;
    if (!db.queryRows(QStringLiteral("SELECT \"DEFAULTMAINSERVER\" FROM \"SYSINFOTABLE\""),
                      QList<DbParam>(), &sys, error)) {
        return false;
    }
    options->masterNodeName
        = (sys.isEmpty() || sys.first().isEmpty()) ? QString() : textOf(sys.first().at(0));

    return readIds(
               db,
               QStringLiteral("SELECT \"YCSIGNALID\" FROM \"RTANALOG\" ORDER BY \"YCSIGNALID\""),
               &options->analogIds, error)
           && readIds(
               db,
               QStringLiteral("SELECT \"YXSIGNALID\" FROM \"RTDIGITAL\" ORDER BY \"YXSIGNALID\""),
               &options->digitalIds, error)
           && readIds(
               db, QStringLiteral("SELECT \"YMSIGNALID\" FROM \"RTPOWER\" ORDER BY \"YMSIGNALID\""),
               &options->powerIds, error);
}

} // namespace standby
} // namespace arp
