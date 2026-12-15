#include "node_config.h"

#include "arp/db/database.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QList>
#include <QSaveFile>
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

    return loadPointTableIds(db, QStringList(), &options->analogIds, &options->digitalIds,
                             &options->powerIds, error);
}

bool loadPointTableIds(arp::db::Database &db, const QStringList &changedTables,
                       std::vector<qint64> *analogIds, std::vector<qint64> *digitalIds,
                       std::vector<qint64> *powerIds, QString *error)
{
    const bool reloadAll = changedTables.isEmpty();
    if ((reloadAll || changedTables.contains(QStringLiteral("RTANALOG"))) && analogIds != nullptr) {
        std::vector<qint64> next;
        if (!readIds(
                db,
                QStringLiteral("SELECT \"YCSIGNALID\" FROM \"RTANALOG\" ORDER BY \"YCSIGNALID\""),
                &next, error)) {
            return false;
        }
        analogIds->swap(next);
    }
    if ((reloadAll || changedTables.contains(QStringLiteral("RTDIGITAL")))
        && digitalIds != nullptr) {
        std::vector<qint64> next;
        if (!readIds(
                db,
                QStringLiteral("SELECT \"YXSIGNALID\" FROM \"RTDIGITAL\" ORDER BY \"YXSIGNALID\""),
                &next, error)) {
            return false;
        }
        digitalIds->swap(next);
    }
    if ((reloadAll || changedTables.contains(QStringLiteral("RTPOWER"))) && powerIds != nullptr) {
        std::vector<qint64> next;
        if (!readIds(
                db,
                QStringLiteral("SELECT \"YMSIGNALID\" FROM \"RTPOWER\" ORDER BY \"YMSIGNALID\""),
                &next, error)) {
            return false;
        }
        powerIds->swap(next);
    }
    return true;
}

namespace {

QJsonArray encodeIds(const std::vector<qint64> &ids)
{
    QJsonArray array;
    for (std::size_t i = 0; i < ids.size(); ++i) {
        array.append(QString::number(ids[i]));
    }
    return array;
}

void decodeIds(const QJsonArray &array, std::vector<qint64> *out)
{
    out->clear();
    out->reserve(static_cast<std::size_t>(array.size()));
    for (int i = 0; i < array.size(); ++i) {
        bool ok = false;
        const qint64 value = array.at(i).toString().toLongLong(&ok);
        if (ok) {
            out->push_back(value);
        }
    }
}

} // namespace

bool saveNodeConfigCache(const QString &cachePath, const PairNodeOptions &options, QString *error)
{
    if (cachePath.trimmed().isEmpty()) {
        return true;
    }
    QJsonObject root;
    root[QStringLiteral("version")] = 1;
    root[QStringLiteral("nodeName")] = options.nodeName;
    root[QStringLiteral("peerName")] = options.peerName;
    root[QStringLiteral("masterNodeName")] = options.masterNodeName;
    root[QStringLiteral("hostSlaveProp")] = options.hostSlaveProp;
    root[QStringLiteral("peerHostSlaveProp")] = options.peerHostSlaveProp;
    root[QStringLiteral("localAddressA")] = options.localAddressA;
    root[QStringLiteral("peerAddressA")] = options.peerAddressA;
    root[QStringLiteral("planeB")] = options.planeB;
    root[QStringLiteral("localAddressB")] = options.localAddressB;
    root[QStringLiteral("peerAddressB")] = options.peerAddressB;
    root[QStringLiteral("analogIds")] = encodeIds(options.analogIds);
    root[QStringLiteral("digitalIds")] = encodeIds(options.digitalIds);
    root[QStringLiteral("powerIds")] = encodeIds(options.powerIds);
    QSaveFile file(cachePath);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法写入节点配置缓存 %1：%2").arg(cachePath, file.errorString());
        }
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    if (!file.commit()) {
        if (error != nullptr) {
            *error = QStringLiteral("提交节点配置缓存 %1 失败：%2").arg(cachePath, file.errorString());
        }
        return false;
    }
    return true;
}

bool loadNodeConfigCache(const QString &cachePath, PairNodeOptions *options, QString *error)
{
    if (cachePath.trimmed().isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("未指定节点配置缓存路径");
        }
        return false;
    }
    QFile file(cachePath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法读取节点配置缓存 %1：%2").arg(cachePath, file.errorString());
        }
        return false;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
    if (!doc.isObject()) {
        if (error != nullptr) {
            *error = QStringLiteral("节点配置缓存 %1 格式无效").arg(cachePath);
        }
        return false;
    }
    const QJsonObject root = doc.object();
    const QString nodeName = root.value(QStringLiteral("nodeName")).toString().trimmed();
    const QString localA = root.value(QStringLiteral("localAddressA")).toString().trimmed();
    const QString peerA = root.value(QStringLiteral("peerAddressA")).toString().trimmed();
    if (nodeName.isEmpty() || localA.isEmpty() || peerA.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("节点配置缓存 %1 缺少必要字段").arg(cachePath);
        }
        return false;
    }
    options->nodeName = nodeName;
    options->peerName = root.value(QStringLiteral("peerName")).toString().trimmed();
    options->masterNodeName = root.value(QStringLiteral("masterNodeName")).toString().trimmed();
    options->hostSlaveProp = root.value(QStringLiteral("hostSlaveProp")).toInt(0);
    options->peerHostSlaveProp = root.value(QStringLiteral("peerHostSlaveProp")).toInt(0);
    options->localAddressA = localA;
    options->peerAddressA = peerA;
    options->planeB = root.value(QStringLiteral("planeB")).toBool(false);
    options->localAddressB = root.value(QStringLiteral("localAddressB")).toString().trimmed();
    options->peerAddressB = root.value(QStringLiteral("peerAddressB")).toString().trimmed();
    decodeIds(root.value(QStringLiteral("analogIds")).toArray(), &options->analogIds);
    decodeIds(root.value(QStringLiteral("digitalIds")).toArray(), &options->digitalIds);
    decodeIds(root.value(QStringLiteral("powerIds")).toArray(), &options->powerIds);
    return true;
}

} // namespace standby
} // namespace arp
