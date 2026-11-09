#include "arp/dbsync/sync_engine.h"

#include <algorithm>

#include <QStringList>

namespace arp {
namespace dbsync {
namespace {

QString zh(const char* text)
{
    return QString::fromUtf8(text);
}

int cmpOpt(const OptInt& left, const OptInt& right)
{
    if (left.present != right.present) {
        return left.present ? 1 : -1;
    }
    if (!left.present || left.value == right.value) {
        return 0;
    }
    return left.value < right.value ? -1 : 1;
}

int cmpTime(const QDateTime& left, const QDateTime& right)
{
    const bool leftValid = left.isValid();
    const bool rightValid = right.isValid();
    if (leftValid != rightValid) {
        return leftValid ? 1 : -1;
    }
    if (!leftValid) {
        return 0;
    }
    const qint64 leftMs = left.toUTC().toMSecsSinceEpoch();
    const qint64 rightMs = right.toUTC().toMSecsSinceEpoch();
    if (leftMs < rightMs) {
        return -1;
    }
    if (leftMs > rightMs) {
        return 1;
    }
    return 0;
}

int cmpText(const QString& left, const QString& right)
{
    return QString::compare(left, right);
}

int cmpVersion(const DbModifyVersionRow& left, const DbModifyVersionRow& right)
{
    if (left.id != right.id) {
        return left.id < right.id ? -1 : 1;
    }
    const int flag = cmpOpt(left.modifyFlag, right.modifyFlag);
    if (flag != 0) {
        return flag;
    }
    const int version = cmpTime(left.dbVersion, right.dbVersion);
    if (version != 0) {
        return version;
    }
    return cmpOpt(left.modifyResult, right.modifyResult);
}

int cmpIndex(const CfgModifyIndexRow& left, const CfgModifyIndexRow& right)
{
    if (left.indexId != right.indexId) {
        return left.indexId < right.indexId ? -1 : 1;
    }
    const int when = cmpTime(left.modifyTime, right.modifyTime);
    if (when != 0) {
        return when;
    }
    if (left.id != right.id) {
        return left.id < right.id ? -1 : 1;
    }
    if (left.saveHistory != right.saveHistory) {
        return left.saveHistory < right.saveHistory ? -1 : 1;
    }
    if (left.indexType != right.indexType) {
        return left.indexType < right.indexType ? -1 : 1;
    }
    const int content = cmpText(left.modifyContent, right.modifyContent);
    if (content != 0) {
        return content;
    }
    const int user = cmpText(left.modifyUser, right.modifyUser);
    if (user != 0) {
        return user;
    }
    return cmpText(left.saveUser, right.saveUser);
}

bool versionLess(const DbModifyVersionRow& left, const DbModifyVersionRow& right)
{
    return cmpVersion(left, right) < 0;
}

bool indexLess(const CfgModifyIndexRow& left, const CfgModifyIndexRow& right)
{
    return cmpIndex(left, right) < 0;
}

bool maxDbVersion(const QVector<DbModifyVersionRow>& rows, QDateTime* out)
{
    bool any = false;
    QDateTime best;
    for (int i = 0; i < rows.size(); ++i) {
        const QDateTime current = rows.at(i).dbVersion;
        if (!current.isValid()) {
            continue;
        }
        if (!any || cmpTime(best, current) < 0) {
            best = current;
            any = true;
        }
    }
    if (any && out != nullptr) {
        *out = best;
    }
    return any;
}

struct ChannelDiff {
    bool same;
    QVector<qint64> discardedIndexIds;
    QString reason;

    ChannelDiff()
        : same(false)
    {
    }
};

bool versionSetsDiffer(const QVector<DbModifyVersionRow>& left,
                       const QVector<DbModifyVersionRow>& right)
{
    QVector<DbModifyVersionRow> a = left;
    QVector<DbModifyVersionRow> b = right;
    std::sort(a.begin(), a.end(), versionLess);
    std::sort(b.begin(), b.end(), versionLess);
    if (a.size() != b.size()) {
        return true;
    }
    for (int i = 0; i < a.size(); ++i) {
        if (cmpVersion(a.at(i), b.at(i)) != 0) {
            return true;
        }
    }
    return false;
}

ChannelDiff diffChannels(const VersionChannelSnapshot& primary,
                         const VersionChannelSnapshot& standby)
{
    QVector<CfgModifyIndexRow> primaryRows = primary.indexes;
    QVector<CfgModifyIndexRow> standbyRows = standby.indexes;
    std::sort(primaryRows.begin(), primaryRows.end(), indexLess);
    std::sort(standbyRows.begin(), standbyRows.end(), indexLess);

    bool missing = false;
    ChannelDiff diff;
    int i = 0;
    int j = 0;
    while (i < primaryRows.size() || j < standbyRows.size()) {
        const bool primaryLeft = i < primaryRows.size();
        const bool standbyLeft = j < standbyRows.size();
        if (standbyLeft && (!primaryLeft || cmpIndex(standbyRows.at(j), primaryRows.at(i)) < 0)) {
            diff.discardedIndexIds.append(standbyRows.at(j).indexId);
            ++j;
            continue;
        }
        if (primaryLeft && (!standbyLeft || cmpIndex(primaryRows.at(i), standbyRows.at(j)) < 0)) {
            missing = true;
            ++i;
            continue;
        }
        ++i;
        ++j;
    }

    const bool versionsDiffer = versionSetsDiffer(primary.versions, standby.versions);
    diff.same = !missing && diff.discardedIndexIds.isEmpty() && !versionsDiffer;
    if (diff.same) {
        diff.reason = zh("已一致");
        return diff;
    }

    QDateTime primaryWatermark;
    QDateTime standbyWatermark;
    const bool primaryHas = maxDbVersion(primary.versions, &primaryWatermark);
    const bool standbyHas = maxDbVersion(standby.versions, &standbyWatermark);
    bool standbyAhead = false;
    if (standbyHas && primaryHas) {
        standbyAhead = cmpTime(primaryWatermark, standbyWatermark) < 0;
    } else if (standbyHas && !primaryHas) {
        standbyAhead = true;
    }

    bool strictlyBehind = false;
    if (primaryHas && !standbyHas) {
        strictlyBehind = true;
    } else if (primaryHas && standbyHas && cmpTime(standbyWatermark, primaryWatermark) < 0) {
        strictlyBehind = true;
    }

    if (standbyAhead) {
        diff.reason = zh("备库超前，主库优先，不回写主库，备库按主库版本通道回退");
    } else if (strictlyBehind) {
        diff.reason = zh("备库落后，按主库版本通道追平");
    } else if (!diff.discardedIndexIds.isEmpty() || versionsDiffer) {
        diff.reason = zh("版本通道分叉，主库优先，备库追平到主库");
    } else {
        diff.reason = zh("备库落后，按主库版本通道追平");
    }
    return diff;
}

enum RoleKind {
    kKindUnresolved = 0,
    kKindPrimary = 1,
    kKindStandby = 2
};

struct TaggedRole {
    qint64 nodeId;
    RoleKind kind;
    QString why;

    TaggedRole()
        : nodeId(0)
        , kind(kKindUnresolved)
    {
    }
};

TaggedRole classifyRole(const NodeRoleRecord& node)
{
    TaggedRole tagged;
    tagged.nodeId = node.nodeId;
    if (node.mainSlaveStatus.present) {
        if (node.mainSlaveStatus.value == kMainSlaveStatusMain) {
            tagged.kind = kKindPrimary;
            return tagged;
        }
        if (node.mainSlaveStatus.value == kMainSlaveStatusSlave) {
            tagged.kind = kKindStandby;
            return tagged;
        }
        tagged.why = zh("节点 %1 的 MAINSLAVESTATUS=%2 无法对应主或备，拒绝同步")
                         .arg(node.nodeId)
                         .arg(node.mainSlaveStatus.value);
        return tagged;
    }
    if (node.hostSlaveProp == kHostSlavePropHost) {
        tagged.kind = kKindPrimary;
        return tagged;
    }
    if (node.hostSlaveProp == kHostSlavePropSlave) {
        tagged.kind = kKindStandby;
        return tagged;
    }
    tagged.why = zh("节点 %1 的 MAINSLAVESTATUS 为空且 HOSTSLAVEPROP=%2 无法对应主或备，拒绝同步")
                     .arg(node.nodeId)
                     .arg(node.hostSlaveProp);
    return tagged;
}

bool containsId(const QVector<qint64>& ids, qint64 nodeId)
{
    for (int i = 0; i < ids.size(); ++i) {
        if (ids.at(i) == nodeId) {
            return true;
        }
    }
    return false;
}

QString publishProblem(const VersionChannelSnapshot& snapshot)
{
    const QString table = QString::fromLatin1(col::kDbModifyVersion);
    for (int i = 0; i < snapshot.versions.size(); ++i) {
        const DbModifyVersionRow& row = snapshot.versions.at(i);
        if (row.modifyFlag.present && row.modifyFlag.value == kModifyFlagPending) {
            const bool success = row.modifyResult.present
                && row.modifyResult.value == kModifyResultSuccess;
            if (!success) {
                return zh("主库 %1.ID=%2 修改未完成，暂不同步").arg(table).arg(row.id);
            }
            continue;
        }
        if (row.modifyFlag.present && row.modifyFlag.value != kModifyFlagIdle) {
            return zh("主库 %1.ID=%2 的 MODIFYFLAG=%3 无法判断是否可同步")
                .arg(table)
                .arg(row.id)
                .arg(row.modifyFlag.value);
        }
        if (!row.modifyFlag.present && row.modifyResult.present
            && row.modifyResult.value != kModifyResultSuccess) {
            return zh("主库 %1.ID=%2 的 MODIFYRESULT=%3，修改未成功，暂不同步")
                .arg(table)
                .arg(row.id)
                .arg(row.modifyResult.value);
        }
    }
    return QString();
}

struct BoundChannels {
    bool ok;
    QString reason;
    IDbModifyVersionChannel* primary;
    QVector<qint64> standbyIds;
    QVector<IDbModifyVersionChannel*> standbyChannels;

    BoundChannels()
        : ok(false)
        , primary(nullptr)
    {
    }
};

BoundChannels bindChannels(const RoleDecision& roles, const QVector<ChannelEndpoint>& endpoints)
{
    BoundChannels bound;
    for (int i = 0; i < endpoints.size(); ++i) {
        for (int j = i + 1; j < endpoints.size(); ++j) {
            if (endpoints.at(i).nodeId == endpoints.at(j).nodeId) {
                bound.reason = zh("NODEID %1 的版本通道重复，拒绝同步").arg(endpoints.at(i).nodeId);
                return bound;
            }
            if (endpoints.at(i).channel != nullptr
                && endpoints.at(i).channel == endpoints.at(j).channel) {
                bound.reason = zh("两个节点共用同一个版本通道对象，拒绝同步");
                return bound;
            }
        }
    }

    QVector<qint64> roleIds;
    roleIds.append(roles.primaryNodeId);
    for (int i = 0; i < roles.standbyNodeIds.size(); ++i) {
        roleIds.append(roles.standbyNodeIds.at(i));
    }

    for (int i = 0; i < endpoints.size(); ++i) {
        if (endpoints.at(i).channel == nullptr) {
            bound.reason = zh("节点 %1 的版本通道为空，拒绝同步").arg(endpoints.at(i).nodeId);
            return bound;
        }
        if (!containsId(roleIds, endpoints.at(i).nodeId)) {
            bound.reason = zh("版本通道节点 %1 不在本次主备角色中，拒绝同步")
                               .arg(endpoints.at(i).nodeId);
            return bound;
        }
    }

    for (int r = 0; r < roleIds.size(); ++r) {
        const qint64 nodeId = roleIds.at(r);
        IDbModifyVersionChannel* found = nullptr;
        int count = 0;
        for (int i = 0; i < endpoints.size(); ++i) {
            if (endpoints.at(i).nodeId == nodeId) {
                found = endpoints.at(i).channel;
                ++count;
            }
        }
        if (count != 1 || found == nullptr) {
            bound.reason = zh("节点 %1 没有版本通道，拒绝同步").arg(nodeId);
            return bound;
        }
        if (nodeId == roles.primaryNodeId) {
            bound.primary = found;
        } else {
            bound.standbyIds.append(nodeId);
            bound.standbyChannels.append(found);
        }
    }
    bound.ok = true;
    return bound;
}

} // namespace

RoleDecision resolveNodeRoles(const QVector<NodeRoleRecord>& nodes)
{
    RoleDecision decision;
    if (nodes.isEmpty()) {
        decision.reason = zh("没有节点，拒绝同步");
        return decision;
    }
    for (int i = 0; i < nodes.size(); ++i) {
        for (int j = i + 1; j < nodes.size(); ++j) {
            if (nodes.at(i).nodeId == nodes.at(j).nodeId) {
                decision.reason = zh("NODEID %1 重复，拒绝同步").arg(nodes.at(i).nodeId);
                return decision;
            }
        }
    }

    QVector<TaggedRole> tagged;
    tagged.reserve(nodes.size());
    for (int i = 0; i < nodes.size(); ++i) {
        tagged.append(classifyRole(nodes.at(i)));
    }

    QVector<qint64> mains;
    QVector<qint64> standbys;
    for (int i = 0; i < tagged.size(); ++i) {
        if (tagged.at(i).kind == kKindPrimary) {
            mains.append(tagged.at(i).nodeId);
        } else if (tagged.at(i).kind == kKindStandby) {
            standbys.append(tagged.at(i).nodeId);
        }
    }
    std::sort(mains.begin(), mains.end());
    std::sort(standbys.begin(), standbys.end());

    if (mains.size() >= 2) {
        QStringList parts;
        for (int i = 0; i < mains.size(); ++i) {
            parts.append(QString::number(mains.at(i)));
        }
        decision.reason = zh("双主，拒绝同步。节点 %1 同时为主").arg(parts.join(QString(",")));
        return decision;
    }

    bool unresolved = false;
    qint64 unresolvedId = 0;
    QString unresolvedWhy;
    for (int i = 0; i < tagged.size(); ++i) {
        if (tagged.at(i).kind != kKindUnresolved) {
            continue;
        }
        if (!unresolved || tagged.at(i).nodeId < unresolvedId) {
            unresolved = true;
            unresolvedId = tagged.at(i).nodeId;
            unresolvedWhy = tagged.at(i).why;
        }
    }
    if (unresolved) {
        decision.reason = unresolvedWhy;
        return decision;
    }
    if (mains.isEmpty()) {
        decision.reason = zh("无主库，拒绝同步");
        return decision;
    }
    if (standbys.isEmpty()) {
        decision.reason = zh("无备库，拒绝同步");
        return decision;
    }

    decision.ok = true;
    decision.primaryNodeId = mains.at(0);
    decision.standbyNodeIds = standbys;
    return decision;
}

bool versionChannelsEqual(const VersionChannelSnapshot& left, const VersionChannelSnapshot& right)
{
    return diffChannels(left, right).same;
}

SyncEngine::SyncEngine()
{
}

QString SyncEngine::lastReason() const
{
    return m_last.reason;
}

const SyncReport& SyncEngine::lastReport() const
{
    return m_last;
}

SyncReport SyncEngine::run(const QVector<NodeRoleRecord>& nodes,
                           const QVector<ChannelEndpoint>& endpoints)
{
    SyncReport report;
    const RoleDecision roles = resolveNodeRoles(nodes);
    if (!roles.ok) {
        report.decision = kSyncRefused;
        report.reason = roles.reason;
        m_last = report;
        return report;
    }
    report.primaryNodeId = roles.primaryNodeId;

    const BoundChannels bound = bindChannels(roles, endpoints);
    if (!bound.ok || bound.primary == nullptr) {
        report.decision = kSyncRefused;
        report.reason = bound.reason.isEmpty() ? zh("版本通道无法绑定，拒绝同步") : bound.reason;
        m_last = report;
        return report;
    }

    const VersionChannelSnapshot primarySnap = bound.primary->read();
    const QString invalid = validateVersionChannel(primarySnap);
    if (!invalid.isEmpty()) {
        report.decision = kSyncRefused;
        report.reason = invalid;
        m_last = report;
        return report;
    }
    const QString gate = publishProblem(primarySnap);
    if (!gate.isEmpty()) {
        report.decision = kSyncDeferred;
        report.reason = gate;
        m_last = report;
        return report;
    }

    bool anyCaught = false;
    bool anyRefused = false;
    QStringList reasons;
    for (int i = 0; i < bound.standbyChannels.size(); ++i) {
        IDbModifyVersionChannel* standby = bound.standbyChannels.at(i);
        StandbySyncResult one;
        one.nodeId = bound.standbyIds.at(i);
        const VersionChannelSnapshot standbySnap = standby->read();
        const ChannelDiff diff = diffChannels(primarySnap, standbySnap);
        if (diff.same) {
            one.decision = kSyncAlreadyAligned;
            one.reason = diff.reason;
        } else {
            QString error;
            // 只写备侧版本通道。主库 read 之后不再写入。
            if (!standby->replaceWith(primarySnap, &error)) {
                one.decision = kSyncRefused;
                one.reason = error.isEmpty() ? zh("备库版本通道写入失败") : error;
                anyRefused = true;
            } else {
                one.decision = kSyncCaughtUp;
                one.reason = diff.reason;
                one.copiedIndexCount = primarySnap.indexes.size();
                one.discardedIndexIds = diff.discardedIndexIds;
                anyCaught = true;
            }
        }
        reasons.append(one.reason);
        report.standbys.append(one);
    }

    if (anyRefused) {
        report.decision = kSyncRefused;
    } else if (anyCaught) {
        report.decision = kSyncCaughtUp;
    } else {
        report.decision = kSyncAlreadyAligned;
    }
    report.reason = reasons.join(zh("；"));
    m_last = report;
    return report;
}

} // namespace dbsync
} // namespace arp
