#if (defined(_MSC_VER) && _MSVC_LANG > 201402L) || (!defined(_MSC_VER) && (__cplusplus < 201103L || __cplusplus >= 201402L))
#error "arp_dbmodify must be compiled as C++11"
#endif

#include "arp/dbmodify/dbmodifyserver.h"

#include <QHash>
#include <QMutexLocker>

#include <algorithm>
#include <limits>

namespace arp {
namespace dbmodify {

namespace {

struct PreparedItem {
    qint64 tableType;
    qint64 tableId;
    Nullable<QString> tableName;
    qint64 recordId;
    qint64 modifyType;
    qint64 dbType;
    Nullable<QString> contentBefore;
    Nullable<QString> contentAfter;
    Nullable<QString> res;

    PreparedItem()
        : tableType(0), tableId(0), recordId(0), modifyType(0), dbType(0) {}
};

struct PreparedSync {
    bool refreshOnly;
    QVector<CfgModifyIndexLogRow> indexLogs;
    QVector<CfgModifyLogRow> modifyLogs;
    QVector<RtModifyOnlineRow> onlineRows;
    QVector<TableModifyTimeRow> tableTimes;
    Nullable<DbModifyVersionRow> dbVersion;

    PreparedSync() : refreshOnly(false) {}
};

QDateTime oracleNow() {
    const QDateTime now = QDateTime::currentDateTime();
    const QTime clock = now.time();
    return QDateTime(now.date(),
                     QTime(clock.hour(), clock.minute(), clock.second()),
                     now.timeSpec());
}

bool toOracleDate(const QDateTime& in, QDateTime* out) {
    if (!in.isValid()) {
        return false;
    }
    const QTime clock = in.time();
    const QDateTime trimmed(in.date(),
                            QTime(clock.hour(), clock.minute(), clock.second()),
                            in.timeSpec());
    if (!trimmed.isValid()) {
        return false;
    }
    *out = trimmed;
    return true;
}

bool normalizeOptionalText(const Nullable<QString>& in,
                           int maxChars,
                           const QString& column,
                           Nullable<QString>* out,
                           QString* error) {
    if (in.isNull || in.value.isEmpty()) {
        *out = Nullable<QString>::null();
        return true;
    }
    if (in.value.length() > maxChars) {
        *error = column + QStringLiteral(" 超过 VARCHAR2 长度");
        return false;
    }
    *out = Nullable<QString>::from(in.value);
    return true;
}

bool normalizeRequiredText(const QString& in,
                           int maxChars,
                           const QString& column,
                           QString* out,
                           QString* error) {
    if (in.isEmpty()) {
        *error = column + QStringLiteral(" 不能为空");
        return false;
    }
    if (in.length() > maxChars) {
        *error = column + QStringLiteral(" 超过 VARCHAR2 长度");
        return false;
    }
    *out = in;
    return true;
}

bool normalizeOptionalDate(const Nullable<QDateTime>& in,
                           const QString& column,
                           Nullable<QDateTime>* out,
                           QString* error) {
    if (in.isNull) {
        *out = Nullable<QDateTime>::null();
        return true;
    }
    QDateTime trimmed;
    if (!toOracleDate(in.value, &trimmed)) {
        *error = column + QStringLiteral(" 不是有效时间");
        return false;
    }
    *out = Nullable<QDateTime>::from(trimmed);
    return true;
}

bool canAllocate(qint64 nextId, qint64 count) {
    if (nextId <= 0 || count < 0) {
        return false;
    }
    if (count == 0) {
        return true;
    }
    return nextId <= std::numeric_limits<qint64>::max() - count + 1;
}

struct IndexIdLess {
    bool operator()(const CfgModifyIndexLogRow& left,
                    const CfgModifyIndexLogRow& right) const {
        if (left.indexId != right.indexId) {
            return left.indexId < right.indexId;
        }
        return left.id < right.id;
    }
};

struct ModifyLogLess {
    bool operator()(const CfgModifyLogRow& left, const CfgModifyLogRow& right) const {
        if (left.indexId != right.indexId) {
            return left.indexId < right.indexId;
        }
        return left.id < right.id;
    }
};

struct OnlineLess {
    bool operator()(const RtModifyOnlineRow& left, const RtModifyOnlineRow& right) const {
        if (left.updateDbVersion != right.updateDbVersion) {
            return left.updateDbVersion < right.updateDbVersion;
        }
        return left.id < right.id;
    }
};

struct TableIdLess {
    bool operator()(const TableModifyTimeRow& left, const TableModifyTimeRow& right) const {
        return left.tableId < right.tableId;
    }
};

bool claimUnique(QHash<qint64, int>* used, qint64 id, const QString& column, QString* error) {
    if (used->contains(id)) {
        *error = column + QStringLiteral(" 重复");
        return false;
    }
    used->insert(id, 1);
    return true;
}

bool validateIndexRow(const CfgModifyIndexLogRow& row, QString* error) {
    QString user;
    QString saver;
    Nullable<QString> content;
    QDateTime when;
    if (!normalizeRequiredText(row.modifyUser, kCfgModifyUserChars,
                               QStringLiteral("MODIFYUSER"), &user, error)) {
        return false;
    }
    if (!normalizeRequiredText(row.saveUser, kCfgSaveUserChars,
                               QStringLiteral("SAVEUSER"), &saver, error)) {
        return false;
    }
    if (!normalizeOptionalText(row.modifyContent, kCfgModifyContentChars,
                               QStringLiteral("MODIFYCONTENT"), &content, error)) {
        return false;
    }
    if (!toOracleDate(row.modifyTime, &when)) {
        *error = QStringLiteral("MODIFYTIME 不是有效时间");
        return false;
    }
    return true;
}

bool validateModifyLog(const CfgModifyLogRow& row, QString* error) {
    Nullable<QString> before;
    Nullable<QString> after;
    Nullable<QString> res;
    if (!normalizeOptionalText(row.contentBefore, kCfgContentBeforeChars,
                               QStringLiteral("CONTENTBEFORE"), &before, error)) {
        return false;
    }
    if (!normalizeOptionalText(row.contentAfter, kCfgContentAfterChars,
                               QStringLiteral("CONTENTAFTER"), &after, error)) {
        return false;
    }
    if (!normalizeOptionalText(row.res, kCfgModifyLogResChars,
                               QStringLiteral("RES"), &res, error)) {
        return false;
    }
    return true;
}

bool validateOnlineRow(const RtModifyOnlineRow& row, QString* error) {
    Nullable<QString> tableName;
    Nullable<QDateTime> when;
    if (!normalizeOptionalText(row.tableName, kTableNameChars,
                               QStringLiteral("TABLENAME"), &tableName, error)) {
        return false;
    }
    if (!normalizeOptionalDate(row.modifyTime, QStringLiteral("MODIFYTIME"), &when, error)) {
        return false;
    }
    return true;
}

bool validateTableTime(const TableModifyTimeRow& row, QString* error) {
    Nullable<QString> tableName;
    Nullable<QDateTime> when;
    if (!normalizeOptionalText(row.tableName, kTableNameChars,
                               QStringLiteral("TABLENAME"), &tableName, error)) {
        return false;
    }
    if (!normalizeOptionalDate(row.modifyTime, QStringLiteral("MODIFYTIME"), &when, error)) {
        return false;
    }
    return true;
}

bool validateVersionRow(const DbModifyVersionRow& row, QString* error) {
    Nullable<QDateTime> when;
    if (!normalizeOptionalDate(row.dbVersion, QStringLiteral("DBVERSION"), &when, error)) {
        return false;
    }
    return true;
}

void copyNormalizedIndex(const CfgModifyIndexLogRow& row, CfgModifyIndexLogRow* out) {
    QString ignored;
    *out = row;
    normalizeRequiredText(row.modifyUser, kCfgModifyUserChars,
                          QStringLiteral("MODIFYUSER"), &out->modifyUser, &ignored);
    normalizeRequiredText(row.saveUser, kCfgSaveUserChars,
                          QStringLiteral("SAVEUSER"), &out->saveUser, &ignored);
    normalizeOptionalText(row.modifyContent, kCfgModifyContentChars,
                          QStringLiteral("MODIFYCONTENT"), &out->modifyContent, &ignored);
    toOracleDate(row.modifyTime, &out->modifyTime);
}

void copyNormalizedLog(const CfgModifyLogRow& row, CfgModifyLogRow* out) {
    QString ignored;
    *out = row;
    normalizeOptionalText(row.contentBefore, kCfgContentBeforeChars,
                          QStringLiteral("CONTENTBEFORE"), &out->contentBefore, &ignored);
    normalizeOptionalText(row.contentAfter, kCfgContentAfterChars,
                          QStringLiteral("CONTENTAFTER"), &out->contentAfter, &ignored);
    normalizeOptionalText(row.res, kCfgModifyLogResChars,
                          QStringLiteral("RES"), &out->res, &ignored);
}

void copyNormalizedOnline(const RtModifyOnlineRow& row, RtModifyOnlineRow* out) {
    QString ignored;
    *out = row;
    normalizeOptionalText(row.tableName, kTableNameChars,
                          QStringLiteral("TABLENAME"), &out->tableName, &ignored);
    normalizeOptionalDate(row.modifyTime, QStringLiteral("MODIFYTIME"),
                          &out->modifyTime, &ignored);
}

void copyNormalizedTable(const TableModifyTimeRow& row, TableModifyTimeRow* out) {
    QString ignored;
    *out = row;
    normalizeOptionalText(row.tableName, kTableNameChars,
                          QStringLiteral("TABLENAME"), &out->tableName, &ignored);
    normalizeOptionalDate(row.modifyTime, QStringLiteral("MODIFYTIME"),
                          &out->modifyTime, &ignored);
}

void copyNormalizedVersion(const DbModifyVersionRow& row, DbModifyVersionRow* out) {
    QString ignored;
    *out = row;
    normalizeOptionalDate(row.dbVersion, QStringLiteral("DBVERSION"),
                          &out->dbVersion, &ignored);
}

bool prepareSnapshot(const VersionSyncSnapshot& snapshot,
                     qint64 localVersion,
                     const QSet<qint64>& existingIndexIds,
                     const QSet<qint64>& existingLogIds,
                     const QSet<qint64>& existingOnlineIds,
                     PreparedSync* prepared,
                     QString* error) {
    if (snapshot.sinceVersion < 0 || snapshot.currentVersion < 0) {
        *error = QStringLiteral("版本号不能为负");
        return false;
    }
    if (snapshot.sinceVersion != localVersion) {
        *error = QStringLiteral("同步起点不是当前 UPDATEDBVERSION");
        return false;
    }
    if (snapshot.currentVersion < snapshot.sinceVersion) {
        *error = QStringLiteral("同步包版本回退");
        return false;
    }

    prepared->refreshOnly = snapshot.currentVersion == snapshot.sinceVersion;
    if (prepared->refreshOnly) {
        if (!snapshot.indexLogs.isEmpty() || !snapshot.modifyLogs.isEmpty() ||
            !snapshot.onlineRows.isEmpty()) {
            *error = QStringLiteral("已同步版本不应再携带日志");
            return false;
        }
    } else if (snapshot.onlineRows.isEmpty() || snapshot.indexLogs.isEmpty() ||
               snapshot.modifyLogs.isEmpty()) {
        *error = QStringLiteral("增量同步包缺少日志");
        return false;
    }

    if (snapshot.currentVersion == 0) {
        if (!snapshot.dbModifyVersion.isNull || !snapshot.tableModifyTimes.isEmpty()) {
            *error = QStringLiteral("空库同步包不应携带版本行");
            return false;
        }
        return true;
    }
    if (snapshot.dbModifyVersion.isNull) {
        *error = QStringLiteral("同步包缺少 DBMODIFYVERSION");
        return false;
    }
    if (!validateVersionRow(snapshot.dbModifyVersion.value, error)) {
        return false;
    }
    copyNormalizedVersion(snapshot.dbModifyVersion.value, &prepared->dbVersion.value);
    prepared->dbVersion.isNull = false;

    QHash<qint64, int> tableIds;
    QVector<TableModifyTimeRow> tableTimes = snapshot.tableModifyTimes;
    std::sort(tableTimes.begin(), tableTimes.end(), TableIdLess());
    for (int i = 0; i < tableTimes.size(); ++i) {
        if (!validateTableTime(tableTimes.at(i), error)) {
            return false;
        }
        if (!claimUnique(&tableIds, tableTimes.at(i).tableId, QStringLiteral("TABLEID"), error)) {
            return false;
        }
        TableModifyTimeRow normalized;
        copyNormalizedTable(tableTimes.at(i), &normalized);
        prepared->tableTimes.push_back(normalized);
    }

    if (prepared->refreshOnly) {
        return true;
    }

    QVector<RtModifyOnlineRow> onlineRows = snapshot.onlineRows;
    std::sort(onlineRows.begin(), onlineRows.end(), OnlineLess());
    qint64 lastVersion = snapshot.sinceVersion;
    QHash<qint64, int> onlineCount;
    QHash<qint64, int> onlineIds;
    for (int i = 0; i < onlineRows.size(); ++i) {
        const RtModifyOnlineRow& row = onlineRows.at(i);
        if (!validateOnlineRow(row, error)) {
            return false;
        }
        if (existingOnlineIds.contains(row.id)) {
            *error = QStringLiteral("RTMODIFYONLINE.ID 已存在");
            return false;
        }
        if (!claimUnique(&onlineIds, row.id, QStringLiteral("RTMODIFYONLINE.ID"), error)) {
            return false;
        }
        if (row.updateDbVersion <= snapshot.sinceVersion ||
            row.updateDbVersion > snapshot.currentVersion) {
            *error = QStringLiteral("UPDATEDBVERSION 不在同步区间");
            return false;
        }
        if (row.updateDbVersion == lastVersion) {
            // 同一版本的下一条记录。
        } else if (lastVersion < std::numeric_limits<qint64>::max() &&
                   row.updateDbVersion == lastVersion + 1) {
            lastVersion = row.updateDbVersion;
        } else {
            *error = QStringLiteral("UPDATEDBVERSION 不连续");
            return false;
        }
        onlineCount[row.updateDbVersion] = onlineCount.value(row.updateDbVersion) + 1;
        RtModifyOnlineRow normalized;
        copyNormalizedOnline(row, &normalized);
        prepared->onlineRows.push_back(normalized);
    }
    if (lastVersion != snapshot.currentVersion) {
        *error = QStringLiteral("UPDATEDBVERSION 未覆盖到当前版本");
        return false;
    }

    QVector<CfgModifyIndexLogRow> indexLogs = snapshot.indexLogs;
    std::sort(indexLogs.begin(), indexLogs.end(), IndexIdLess());
    const qint64 versionCount = snapshot.currentVersion - snapshot.sinceVersion;
    if (static_cast<qint64>(indexLogs.size()) != versionCount) {
        *error = QStringLiteral("CFGMODIFYINDEXLOG 与版本数不一致");
        return false;
    }
    QHash<qint64, int> indexIds;
    qint64 expectIndex = snapshot.sinceVersion;
    for (int i = 0; i < indexLogs.size(); ++i) {
        const CfgModifyIndexLogRow& row = indexLogs.at(i);
        if (!validateIndexRow(row, error)) {
            return false;
        }
        if (existingIndexIds.contains(row.id)) {
            *error = QStringLiteral("CFGMODIFYINDEXLOG.ID 已存在");
            return false;
        }
        if (!claimUnique(&indexIds, row.id, QStringLiteral("CFGMODIFYINDEXLOG.ID"), error)) {
            return false;
        }
        if (expectIndex == std::numeric_limits<qint64>::max()) {
            *error = QStringLiteral("CFGMODIFYINDEXLOG.INDEXID 与版本号不一致");
            return false;
        }
        ++expectIndex;
        if (row.indexId != expectIndex) {
            *error = QStringLiteral("CFGMODIFYINDEXLOG.INDEXID 与版本号不一致");
            return false;
        }
        CfgModifyIndexLogRow normalized;
        copyNormalizedIndex(row, &normalized);
        prepared->indexLogs.push_back(normalized);
    }

    QVector<CfgModifyLogRow> modifyLogs = snapshot.modifyLogs;
    std::sort(modifyLogs.begin(), modifyLogs.end(), ModifyLogLess());
    QHash<qint64, int> logCount;
    QHash<qint64, int> logIds;
    for (int i = 0; i < modifyLogs.size(); ++i) {
        const CfgModifyLogRow& row = modifyLogs.at(i);
        if (!validateModifyLog(row, error)) {
            return false;
        }
        if (existingLogIds.contains(row.id)) {
            *error = QStringLiteral("CFGMODIFYLOG.ID 已存在");
            return false;
        }
        if (!claimUnique(&logIds, row.id, QStringLiteral("CFGMODIFYLOG.ID"), error)) {
            return false;
        }
        if (row.indexId <= snapshot.sinceVersion || row.indexId > snapshot.currentVersion) {
            *error = QStringLiteral("CFGMODIFYLOG.INDEXID 不在同步区间");
            return false;
        }
        logCount[row.indexId] = logCount.value(row.indexId) + 1;
        CfgModifyLogRow normalized;
        copyNormalizedLog(row, &normalized);
        prepared->modifyLogs.push_back(normalized);
    }

    for (qint64 ver = snapshot.sinceVersion + 1;; ++ver) {
        if (onlineCount.value(ver) < 1 || logCount.value(ver) != onlineCount.value(ver)) {
            *error = QStringLiteral("同一版本的明细与在线记录数量不一致");
            return false;
        }
        if (ver == snapshot.currentVersion) {
            break;
        }
    }
    return true;
}

void raiseNextId(qint64* nextId, qint64 id) {
    if (*nextId == 0 || id <= 0) {
        return;
    }
    if (id == std::numeric_limits<qint64>::max()) {
        *nextId = 0;
        return;
    }
    if (id + 1 > *nextId) {
        *nextId = id + 1;
    }
}

}  // namespace

DbModifyServer::DbModifyServer()
    : m_version(0),
      m_nextIndexLogId(1),
      m_nextModifyLogId(1),
      m_nextOnlineId(1) {}

CommitResult DbModifyServer::commit(const OnlineModifyBatch& batch) {
    QMutexLocker locker(&m_mutex);
    if (batch.items.isEmpty()) {
        return CommitResult::failure(QStringLiteral("修改批次没有明细"));
    }
    if (m_version == std::numeric_limits<qint64>::max()) {
        return CommitResult::failure(QStringLiteral("UPDATEDBVERSION 已到上限"));
    }

    const qint64 itemCount = static_cast<qint64>(batch.items.size());
    if (!canAllocate(m_nextIndexLogId, 1) || !canAllocate(m_nextModifyLogId, itemCount) ||
        !canAllocate(m_nextOnlineId, itemCount)) {
        return CommitResult::failure(QStringLiteral("日志主键已到上限"));
    }

    QString error;
    QString modifyUser;
    QString saveUser;
    Nullable<QString> modifyContent;
    if (!normalizeRequiredText(batch.modifyUser, kCfgModifyUserChars,
                               QStringLiteral("MODIFYUSER"), &modifyUser, &error)) {
        return CommitResult::failure(error);
    }
    if (!normalizeRequiredText(batch.saveUser, kCfgSaveUserChars,
                               QStringLiteral("SAVEUSER"), &saveUser, &error)) {
        return CommitResult::failure(error);
    }
    if (!normalizeOptionalText(batch.modifyContent, kCfgModifyContentChars,
                               QStringLiteral("MODIFYCONTENT"), &modifyContent, &error)) {
        return CommitResult::failure(error);
    }

    QDateTime modifyTime;
    if (batch.modifyTime.isNull) {
        modifyTime = oracleNow();
    } else if (!toOracleDate(batch.modifyTime.value, &modifyTime)) {
        return CommitResult::failure(QStringLiteral("MODIFYTIME 不是有效时间"));
    }

    QVector<PreparedItem> prepared;
    prepared.reserve(batch.items.size());
    for (int i = 0; i < batch.items.size(); ++i) {
        const OnlineModifyItem& src = batch.items.at(i);
        PreparedItem item;
        item.tableType = src.tableType;
        item.tableId = src.tableId;
        item.recordId = src.recordId;
        item.modifyType = src.modifyType;
        item.dbType = src.dbType;
        if (!normalizeOptionalText(src.tableName, kTableNameChars,
                                   QStringLiteral("TABLENAME"), &item.tableName, &error)) {
            return CommitResult::failure(error);
        }
        if (!normalizeOptionalText(src.contentBefore, kCfgContentBeforeChars,
                                   QStringLiteral("CONTENTBEFORE"), &item.contentBefore, &error)) {
            return CommitResult::failure(error);
        }
        if (!normalizeOptionalText(src.contentAfter, kCfgContentAfterChars,
                                   QStringLiteral("CONTENTAFTER"), &item.contentAfter, &error)) {
            return CommitResult::failure(error);
        }
        if (!normalizeOptionalText(src.res, kCfgModifyLogResChars,
                                   QStringLiteral("RES"), &item.res, &error)) {
            return CommitResult::failure(error);
        }
        prepared.push_back(item);
    }

    const qint64 version = m_version + 1;
    CfgModifyIndexLogRow indexRow;
    indexRow.id = m_nextIndexLogId;
    indexRow.indexId = version;
    indexRow.modifyTime = modifyTime;
    indexRow.modifyContent = modifyContent;
    indexRow.saveHistory = batch.saveHistory;
    indexRow.modifyUser = modifyUser;
    indexRow.saveUser = saveUser;
    indexRow.indexType = batch.indexType;

    QVector<CfgModifyLogRow> logs;
    QVector<RtModifyOnlineRow> onlineRows;
    logs.reserve(prepared.size());
    onlineRows.reserve(prepared.size());
    qint64 nextLogId = m_nextModifyLogId;
    qint64 nextOnlineId = m_nextOnlineId;
    for (int i = 0; i < prepared.size(); ++i) {
        const PreparedItem& item = prepared.at(i);
        CfgModifyLogRow log;
        log.id = nextLogId;
        log.indexId = version;
        log.tableType = item.tableType;
        log.recordId = item.recordId;
        log.contentBefore = item.contentBefore;
        log.contentAfter = item.contentAfter;
        log.res = item.res;
        logs.push_back(log);
        ++nextLogId;

        RtModifyOnlineRow online;
        online.id = nextOnlineId;
        online.tableType = item.tableType;
        online.tableName = item.tableName;
        online.recordId = item.recordId;
        online.modifyTime = Nullable<QDateTime>::from(modifyTime);
        online.updateDbVersion = version;
        online.modifyType = item.modifyType;
        online.dbType = item.dbType;
        onlineRows.push_back(online);
        ++nextOnlineId;
    }

    QVector<TableModifyTimeRow> tableTimes = m_tableTimes;
    for (int i = 0; i < prepared.size(); ++i) {
        const PreparedItem& item = prepared.at(i);
        int found = -1;
        for (int j = 0; j < tableTimes.size(); ++j) {
            if (tableTimes.at(j).tableId == item.tableId) {
                found = j;
                break;
            }
        }
        if (found < 0) {
            TableModifyTimeRow row;
            row.tableId = item.tableId;
            row.tableName = item.tableName;
            row.modifyTime = Nullable<QDateTime>::from(modifyTime);
            tableTimes.push_back(row);
        } else {
            TableModifyTimeRow& row = tableTimes[found];
            if (!item.tableName.isNull) {
                row.tableName = item.tableName;
            }
            row.modifyTime = Nullable<QDateTime>::from(modifyTime);
        }
    }

    DbModifyVersionRow versionRow;
    versionRow.id = 1;
    versionRow.modifyFlag = Nullable<qint64>::from(kDbModifyFlagPublished);
    versionRow.dbVersion = Nullable<QDateTime>::from(modifyTime);
    versionRow.modifyResult = Nullable<qint64>::from(kDbModifyResultSuccess);

    m_indexLogs.push_back(indexRow);
    m_indexLogIds.insert(indexRow.id);
    for (int i = 0; i < logs.size(); ++i) {
        m_modifyLogs.push_back(logs.at(i));
        m_modifyLogIds.insert(logs.at(i).id);
    }
    for (int i = 0; i < onlineRows.size(); ++i) {
        m_onlineRows.push_back(onlineRows.at(i));
        m_onlineRowIds.insert(onlineRows.at(i).id);
    }
    m_tableTimes.swap(tableTimes);
    m_dbVersion = Nullable<DbModifyVersionRow>::from(versionRow);
    m_nextIndexLogId += 1;
    m_nextModifyLogId = nextLogId;
    m_nextOnlineId = nextOnlineId;
    m_version = version;
    return CommitResult::success(version);
}

SyncResult DbModifyServer::syncAfter(qint64 sinceVersion) const {
    QMutexLocker locker(&m_mutex);
    if (sinceVersion < 0) {
        return SyncResult::failure(QStringLiteral("版本号不能为负"));
    }
    if (sinceVersion > m_version) {
        return SyncResult::failure(QStringLiteral("版本号超出当前 UPDATEDBVERSION"));
    }

    VersionSyncSnapshot snapshot;
    snapshot.sinceVersion = sinceVersion;
    snapshot.currentVersion = m_version;
    snapshot.dbModifyVersion = m_dbVersion;
    for (int i = 0; i < m_indexLogs.size(); ++i) {
        if (m_indexLogs.at(i).indexId > sinceVersion) {
            snapshot.indexLogs.push_back(m_indexLogs.at(i));
        }
    }
    for (int i = 0; i < m_modifyLogs.size(); ++i) {
        if (m_modifyLogs.at(i).indexId > sinceVersion) {
            snapshot.modifyLogs.push_back(m_modifyLogs.at(i));
        }
    }
    for (int i = 0; i < m_onlineRows.size(); ++i) {
        if (m_onlineRows.at(i).updateDbVersion > sinceVersion) {
            snapshot.onlineRows.push_back(m_onlineRows.at(i));
        }
    }
    snapshot.tableModifyTimes = m_tableTimes;
    std::sort(snapshot.tableModifyTimes.begin(), snapshot.tableModifyTimes.end(), TableIdLess());
    return SyncResult::success(snapshot);
}

ApplyResult DbModifyServer::applySync(const VersionSyncSnapshot& snapshot) {
    QMutexLocker locker(&m_mutex);
    PreparedSync prepared;
    QString error;
    if (!prepareSnapshot(snapshot, m_version, m_indexLogIds, m_modifyLogIds, m_onlineRowIds,
                         &prepared, &error)) {
        return ApplyResult::failure(error);
    }

    if (!prepared.refreshOnly) {
        for (int i = 0; i < prepared.indexLogs.size(); ++i) {
            m_indexLogs.push_back(prepared.indexLogs.at(i));
            m_indexLogIds.insert(prepared.indexLogs.at(i).id);
            raiseNextId(&m_nextIndexLogId, prepared.indexLogs.at(i).id);
        }
        for (int i = 0; i < prepared.modifyLogs.size(); ++i) {
            m_modifyLogs.push_back(prepared.modifyLogs.at(i));
            m_modifyLogIds.insert(prepared.modifyLogs.at(i).id);
            raiseNextId(&m_nextModifyLogId, prepared.modifyLogs.at(i).id);
        }
        for (int i = 0; i < prepared.onlineRows.size(); ++i) {
            m_onlineRows.push_back(prepared.onlineRows.at(i));
            m_onlineRowIds.insert(prepared.onlineRows.at(i).id);
            raiseNextId(&m_nextOnlineId, prepared.onlineRows.at(i).id);
        }
        m_version = snapshot.currentVersion;
    }
    if (snapshot.currentVersion > 0) {
        m_dbVersion = prepared.dbVersion;
        m_tableTimes = prepared.tableTimes;
    }
    return ApplyResult::success(m_version);
}

ApplyResult DbModifyServer::resetToSnapshot(const VersionSyncSnapshot& snapshot) {
    QMutexLocker locker(&m_mutex);
    if (snapshot.sinceVersion != 0) {
        return ApplyResult::failure(QStringLiteral("全量重建快照的 sinceVersion 必须为 0"));
    }
    const QSet<qint64> emptyIds;
    PreparedSync prepared;
    QString error;
    if (!prepareSnapshot(snapshot, 0, emptyIds, emptyIds, emptyIds, &prepared, &error)) {
        return ApplyResult::failure(error);
    }

    QSet<qint64> newIndexIds;
    QSet<qint64> newModifyIds;
    QSet<qint64> newOnlineIds;
    qint64 nextIndexId = 1;
    qint64 nextModifyId = 1;
    qint64 nextOnlineId = 1;
    newIndexIds.reserve(prepared.indexLogs.size());
    newModifyIds.reserve(prepared.modifyLogs.size());
    newOnlineIds.reserve(prepared.onlineRows.size());
    for (int i = 0; i < prepared.indexLogs.size(); ++i) {
        const qint64 id = prepared.indexLogs.at(i).id;
        newIndexIds.insert(id);
        raiseNextId(&nextIndexId, id);
    }
    for (int i = 0; i < prepared.modifyLogs.size(); ++i) {
        const qint64 id = prepared.modifyLogs.at(i).id;
        newModifyIds.insert(id);
        raiseNextId(&nextModifyId, id);
    }
    for (int i = 0; i < prepared.onlineRows.size(); ++i) {
        const qint64 id = prepared.onlineRows.at(i).id;
        newOnlineIds.insert(id);
        raiseNextId(&nextOnlineId, id);
    }

    m_indexLogs.swap(prepared.indexLogs);
    m_modifyLogs.swap(prepared.modifyLogs);
    m_onlineRows.swap(prepared.onlineRows);
    m_indexLogIds.swap(newIndexIds);
    m_modifyLogIds.swap(newModifyIds);
    m_onlineRowIds.swap(newOnlineIds);
    if (snapshot.currentVersion > 0) {
        m_dbVersion = prepared.dbVersion;
        m_tableTimes.swap(prepared.tableTimes);
    } else {
        m_dbVersion = Nullable<DbModifyVersionRow>::null();
        m_tableTimes.clear();
    }
    m_nextIndexLogId = nextIndexId;
    m_nextModifyLogId = nextModifyId;
    m_nextOnlineId = nextOnlineId;
    m_version = snapshot.currentVersion;
    return ApplyResult::success(m_version);
}

qint64 DbModifyServer::currentVersion() const {
    QMutexLocker locker(&m_mutex);
    return m_version;
}

}  // namespace dbmodify
}  // namespace arp
