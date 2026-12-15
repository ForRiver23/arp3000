#include "modify_log_store.h"

#include "arp/db/transaction.h"
#include "arp/dbmodify/modify_server.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QList>

#include <algorithm>
#include <cstdio>

namespace arp {
namespace standby {
namespace {

const qint64 kRetryMs = 1000;
// 运行中读库里最大版本的周期。
const qint64 kPollMs = 1000;
const char kDateFormat[] = "yyyy-MM-dd HH:mm:ss";

// 日期列的写入占位与读出表达式按库（arp/db/sql_dialect.h：Oracle、达梦写入用 TO_DATE、读出用 TO_CHAR，
// 其他库直接收发 yyyy-MM-dd HH:mm:ss 文本）。
QString dateColumn(const char *name, const db::SqlDialect &dialect)
{
    return dialect.dateText(QString::fromLatin1(name));
}

DbParam dateParam(const QDateTime &when)
{
    return when.isValid() ? DbParam::text(when.toString(QString::fromLatin1(kDateFormat)))
                          : DbParam::nullParam();
}

DbParam dateParam(const dbmodify::Nullable<QDateTime> &when)
{
    return when.isNull ? DbParam::nullParam() : dateParam(when.value);
}

DbParam textParam(const dbmodify::Nullable<QString> &text)
{
    return text.isNull ? DbParam::nullParam() : DbParam::text(text.value);
}

DbParam integerParam(const dbmodify::Nullable<qint64> &value)
{
    return value.isNull ? DbParam::nullParam() : DbParam::integerParam(value.value);
}

dbmodify::Nullable<qint64> nullableInteger(const DbValue &cell)
{
    return cell.isNull() ? dbmodify::Nullable<qint64>::null()
                         : dbmodify::Nullable<qint64>::from(cell.toInteger());
}

dbmodify::Nullable<QString> nullableText(const DbValue &cell)
{
    // 空串按 Oracle 语义视为 NULL，与 dbmodify 的记法一致。
    return cell.isNull() || cell.text().isEmpty() ? dbmodify::Nullable<QString>::null()
                                                   : dbmodify::Nullable<QString>::from(cell.text());
}

QDateTime dateOf(const DbValue &cell)
{
    QDateTime when = QDateTime::fromString(cell.text(), QString::fromLatin1(kDateFormat));
    if (!when.isValid()) {
        when = QDateTime::fromString(cell.text(), Qt::ISODate);
    }
    return when;
}

dbmodify::Nullable<QDateTime> nullableDate(const DbValue &cell)
{
    const QDateTime when = cell.isNull() ? QDateTime() : dateOf(cell);
    return when.isValid() ? dbmodify::Nullable<QDateTime>::from(when)
                          : dbmodify::Nullable<QDateTime>::null();
}

bool sameDateTime(const QDateTime &left, const QDateTime &right)
{
    if (!left.isValid() && !right.isValid()) {
        return true;
    }
    if (!left.isValid() || !right.isValid()) {
        return false;
    }
    return left.toString(QString::fromLatin1(kDateFormat))
        == right.toString(QString::fromLatin1(kDateFormat));
}

bool sameNullableDate(const dbmodify::Nullable<QDateTime> &left,
                      const dbmodify::Nullable<QDateTime> &right)
{
    if (left.isNull && right.isNull) {
        return true;
    }
    if (left.isNull || right.isNull) {
        return false;
    }
    return sameDateTime(left.value, right.value);
}

bool sameNullableText(const dbmodify::Nullable<QString> &left,
                      const dbmodify::Nullable<QString> &right)
{
    const bool leftEmpty = left.isNull || left.value.isEmpty();
    const bool rightEmpty = right.isNull || right.value.isEmpty();
    if (leftEmpty && rightEmpty) {
        return true;
    }
    if (leftEmpty || rightEmpty) {
        return false;
    }
    return left.value == right.value;
}

dbmodify::VersionSyncSnapshot filterSnapshotRange(const dbmodify::VersionSyncSnapshot &source,
                                                  qint64 sinceExclusive, qint64 untilInclusive)
{
    dbmodify::VersionSyncSnapshot out;
    out.sinceVersion = sinceExclusive;
    out.currentVersion = std::min(source.currentVersion, untilInclusive);
    out.dbModifyVersion = source.dbModifyVersion;
    out.tableModifyTimes = source.tableModifyTimes;
    for (int i = 0; i < source.indexLogs.size(); ++i) {
        const dbmodify::CfgModifyIndexLogRow &row = source.indexLogs.at(i);
        if (row.indexId > sinceExclusive && row.indexId <= untilInclusive) {
            out.indexLogs.push_back(row);
        }
    }
    for (int i = 0; i < source.modifyLogs.size(); ++i) {
        const dbmodify::CfgModifyLogRow &row = source.modifyLogs.at(i);
        if (row.indexId > sinceExclusive && row.indexId <= untilInclusive) {
            out.modifyLogs.push_back(row);
        }
    }
    for (int i = 0; i < source.onlineRows.size(); ++i) {
        const dbmodify::RtModifyOnlineRow &row = source.onlineRows.at(i);
        if (row.updateDbVersion > sinceExclusive && row.updateDbVersion <= untilInclusive) {
            out.onlineRows.push_back(row);
        }
    }
    return out;
}

}  // namespace

ModifyLogStore::ModifyLogStore()
    : m_db(nullptr)
    , m_enabled(false)
    , m_loaded(true)
    , m_disabled(false)
    , m_dialect()
    , m_persistedVersion(0)
    , m_loadedVersion(0)
    , m_runtimeLoads(0)
    , m_nextPollMs(0)
    , m_retryAfterMs(0)
    , m_writes(0)
    , m_failures(0)
    , m_lastFlushUs(0)
{
}

void ModifyLogStore::configure(arp::db::Database *db, const QString &iniPath)
{
    m_db = db;
    m_iniPath = iniPath;
    m_enabled = !iniPath.isEmpty() && db != nullptr;
    m_loaded = !m_enabled;
}

bool ModifyLogStore::enabled() const
{
    return m_enabled && !m_disabled;
}

bool ModifyLogStore::ready() const
{
    return m_loaded;
}

qint64 ModifyLogStore::persistedVersion() const
{
    return m_persistedVersion;
}

qint64 ModifyLogStore::loadedVersion() const
{
    return m_loadedVersion;
}

int ModifyLogStore::runtimeLoads() const
{
    return m_runtimeLoads;
}

int ModifyLogStore::writes() const
{
    return m_writes;
}

int ModifyLogStore::failures() const
{
    return m_failures;
}

qint64 ModifyLogStore::lastFlushUs() const
{
    return m_lastFlushUs;
}

QString ModifyLogStore::lastError() const
{
    return m_lastError;
}

void ModifyLogStore::fail(const QString &error, qint64 nowMs)
{
    if (m_failures == 0 || error != m_lastError) {
        std::fprintf(stderr, "%s: online modify log: %s\n",
                     QCoreApplication::applicationName().toUtf8().constData(),
                     error.toUtf8().constData());
    }
    m_failures += 1;
    m_lastError = error;
    m_retryAfterMs = nowMs + kRetryMs;
    m_db->close();
}

bool ModifyLogStore::connect(QString *error)
{
    if (m_db->isOpen()) {
        return true;
    }
    if (!m_db->loadFromIni(m_iniPath, error) || !m_db->open(error)) {
        return false;
    }
    m_dialect = m_db->dialect();
    return true;
}

bool ModifyLogStore::readLog(qint64 sinceVersion, qint64 untilVersion,
                             dbmodify::VersionSyncSnapshot *snapshot, QString *error)
{
    const QList<DbParam> none;
    QList<DbParam> range;
    range << DbParam::integerParam(sinceVersion) << DbParam::integerParam(untilVersion);
    snapshot->sinceVersion = sinceVersion;
    snapshot->currentVersion = sinceVersion;
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT \"ID\", \"INDEXID\", %1, \"MODIFYCONTENT\", "
                                        "\"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", "
                                        "\"INDEXTYPE\" FROM \"CFGMODIFYINDEXLOG\" "
                                        "WHERE \"INDEXID\" > ? AND \"INDEXID\" <= ? "
                                        "ORDER BY \"INDEXID\", \"ID\"")
                            .arg(dateColumn("MODIFYTIME", m_dialect)),
                        range, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        dbmodify::CfgModifyIndexLogRow out;
        out.id = row.at(0).toInteger();
        out.indexId = row.at(1).toInteger();
        out.modifyTime = dateOf(row.at(2));
        out.modifyContent = nullableText(row.at(3));
        out.saveHistory = row.at(4).toInteger();
        out.modifyUser = row.at(5).text();
        out.saveUser = row.at(6).text();
        out.indexType = row.at(7).toInteger();
        snapshot->indexLogs.push_back(out);
    }
    rows.clear();
    if (!m_db->queryRows(QStringLiteral("SELECT \"ID\", \"INDEXID\", \"TABLETYPE\", \"RECORDID\", "
                                        "\"CONTENTBEFORE\", \"CONTENTAFTER\", \"RES\" "
                                        "FROM \"CFGMODIFYLOG\" "
                                        "WHERE \"INDEXID\" > ? AND \"INDEXID\" <= ? "
                                        "ORDER BY \"INDEXID\", \"ID\""),
                        range, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        dbmodify::CfgModifyLogRow out;
        out.id = row.at(0).toInteger();
        out.indexId = row.at(1).toInteger();
        out.tableType = row.at(2).toInteger();
        out.recordId = row.at(3).toInteger();
        out.contentBefore = nullableText(row.at(4));
        out.contentAfter = nullableText(row.at(5));
        out.res = nullableText(row.at(6));
        snapshot->modifyLogs.push_back(out);
    }
    rows.clear();
    if (!m_db->queryRows(QStringLiteral("SELECT \"ID\", \"TABLETYPE\", \"TABLENAME\", "
                                        "\"RECORDID\", %1, \"UPDATEDBVERSION\", \"MODIFYTYPE\", "
                                        "\"DBTYPE\" FROM \"RTMODIFYONLINE\" "
                                        "WHERE \"UPDATEDBVERSION\" > ? AND \"UPDATEDBVERSION\" <= ? "
                                        "ORDER BY \"UPDATEDBVERSION\", \"ID\"")
                            .arg(dateColumn("MODIFYTIME", m_dialect)),
                        range, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        dbmodify::RtModifyOnlineRow out;
        out.id = row.at(0).toInteger();
        out.tableType = row.at(1).toInteger();
        out.tableName = nullableText(row.at(2));
        out.recordId = row.at(3).toInteger();
        out.modifyTime = nullableDate(row.at(4));
        out.updateDbVersion = row.at(5).toInteger();
        out.modifyType = row.at(6).toInteger();
        out.dbType = row.at(7).toInteger();
        snapshot->currentVersion = std::max(snapshot->currentVersion, out.updateDbVersion);
        snapshot->onlineRows.push_back(out);
    }
    rows.clear();
    if (!m_db->queryRows(QStringLiteral("SELECT \"TABLEID\", \"TABLENAME\", %1 "
                                        "FROM \"TABLEMODIFYTIME\" ORDER BY \"TABLEID\"")
                            .arg(dateColumn("MODIFYTIME", m_dialect)),
                        none, &rows, error)) {
        return false;
    }
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        dbmodify::TableModifyTimeRow out;
        out.tableId = row.at(0).toInteger();
        out.tableName = nullableText(row.at(1));
        out.modifyTime = nullableDate(row.at(2));
        snapshot->tableModifyTimes.push_back(out);
    }
    rows.clear();
    // dbmodify 只保留一行 DBMODIFYVERSION；库里有多行时取 ID 最小的一行。
    if (!m_db->queryRows(QStringLiteral("SELECT \"ID\", \"MODIFYFLAG\", %1, \"MODIFYRESULT\" "
                                        "FROM \"DBMODIFYVERSION\" ORDER BY \"ID\"")
                            .arg(dateColumn("DBVERSION", m_dialect)),
                        none, &rows, error)) {
        return false;
    }
    if (!rows.isEmpty()) {
        const DbRow &row = rows.at(0);
        dbmodify::DbModifyVersionRow out;
        out.id = row.at(0).toInteger();
        out.modifyFlag = nullableInteger(row.at(1));
        out.dbVersion = nullableDate(row.at(2));
        out.modifyResult = nullableInteger(row.at(3));
        snapshot->dbModifyVersion = dbmodify::Nullable<dbmodify::DbModifyVersionRow>::from(out);
    }
    return true;
}

bool ModifyLogStore::snapshotsMatch(const dbmodify::VersionSyncSnapshot &left,
                                    const dbmodify::VersionSyncSnapshot &right)
{
    if (left.currentVersion != right.currentVersion
        || left.indexLogs.size() != right.indexLogs.size()
        || left.modifyLogs.size() != right.modifyLogs.size()
        || left.onlineRows.size() != right.onlineRows.size()) {
        return false;
    }
    for (int i = 0; i < left.indexLogs.size(); ++i) {
        const dbmodify::CfgModifyIndexLogRow &a = left.indexLogs.at(i);
        const dbmodify::CfgModifyIndexLogRow &b = right.indexLogs.at(i);
        if (a.id != b.id || a.indexId != b.indexId || !sameDateTime(a.modifyTime, b.modifyTime)
            || !sameNullableText(a.modifyContent, b.modifyContent)
            || a.saveHistory != b.saveHistory || a.modifyUser != b.modifyUser
            || a.saveUser != b.saveUser || a.indexType != b.indexType) {
            return false;
        }
    }
    for (int i = 0; i < left.modifyLogs.size(); ++i) {
        const dbmodify::CfgModifyLogRow &a = left.modifyLogs.at(i);
        const dbmodify::CfgModifyLogRow &b = right.modifyLogs.at(i);
        if (a.id != b.id || a.indexId != b.indexId || a.tableType != b.tableType
            || a.recordId != b.recordId || !sameNullableText(a.contentBefore, b.contentBefore)
            || !sameNullableText(a.contentAfter, b.contentAfter)
            || !sameNullableText(a.res, b.res)) {
            return false;
        }
    }
    for (int i = 0; i < left.onlineRows.size(); ++i) {
        const dbmodify::RtModifyOnlineRow &a = left.onlineRows.at(i);
        const dbmodify::RtModifyOnlineRow &b = right.onlineRows.at(i);
        if (a.id != b.id || a.tableType != b.tableType
            || !sameNullableText(a.tableName, b.tableName) || a.recordId != b.recordId
            || !sameNullableDate(a.modifyTime, b.modifyTime)
            || a.updateDbVersion != b.updateDbVersion || a.modifyType != b.modifyType
            || a.dbType != b.dbType) {
            return false;
        }
    }
    return true;
}

bool ModifyLogStore::readInitialSnapshot(qint64 nowMs, dbmodify::VersionSyncSnapshot *snapshot,
                                         bool *hasData)
{
    if (hasData != nullptr) {
        *hasData = false;
    }
    if (!m_enabled || m_loaded) {
        return true;
    }
    if (nowMs < m_retryAfterMs) {
        return false;
    }
    QString error;
    dbmodify::VersionSyncSnapshot loaded;
    // 先读最大版本作上界：读的过程中工具又提交的下一版不会只读到一半。
    qint64 maxVersion = 0;
    if (!connect(&error) || !currentMaxVersion(&maxVersion, &error)
        || !readLog(0, maxVersion, &loaded, &error)) {
        fail(error, nowMs);
        return false;
    }
    m_loaded = true;
    m_nextPollMs = nowMs + kPollMs;
    if (snapshot != nullptr) {
        *snapshot = loaded;
    }
    if (hasData != nullptr) {
        *hasData = loaded.currentVersion > 0;
    }
    return true;
}

void ModifyLogStore::markLoadApplied(qint64 loadedVersion, qint64 persistedVersion)
{
    m_loadedVersion = loadedVersion;
    m_persistedVersion = persistedVersion;
}

void ModifyLogStore::markLoadDisabled(const QString &error)
{
    m_disabled = true;
    m_lastError = QStringLiteral("库里的改库日志无法装入，不落库：%1").arg(error);
    std::fprintf(stderr, "%s: %s\n", QCoreApplication::applicationName().toUtf8().constData(),
                 m_lastError.toUtf8().constData());
}

bool ModifyLogStore::readNewVersions(qint64 currentVersion, qint64 nowMs,
                                     dbmodify::VersionSyncSnapshot *snapshot, bool *hasNew,
                                     bool forceImmediate, bool *queriedDb)
{
    if (hasNew != nullptr) {
        *hasNew = false;
    }
    if (queriedDb != nullptr) {
        *queriedDb = false;
    }
    if (!m_enabled || m_disabled || !m_loaded
        || (!forceImmediate && nowMs < m_nextPollMs) || nowMs < m_retryAfterMs) {
        return true;
    }
    m_nextPollMs = nowMs + kPollMs;
    if (currentVersion > m_persistedVersion) {
        return true;
    }
    QString error;
    qint64 maxVersion = 0;
    if (!connect(&error) || !currentMaxVersion(&maxVersion, &error)) {
        fail(error, nowMs);
        return false;
    }
    if (maxVersion <= currentVersion) {
        if (queriedDb != nullptr) {
            *queriedDb = true;
        }
        return true;
    }
    dbmodify::VersionSyncSnapshot loaded;
    if (!readLog(currentVersion, maxVersion, &loaded, &error)) {
        fail(error, nowMs);
        return false;
    }
    if (snapshot != nullptr) {
        *snapshot = loaded;
    }
    if (hasNew != nullptr) {
        *hasNew = loaded.currentVersion > currentVersion;
    }
    if (queriedDb != nullptr) {
        *queriedDb = true;
    }
    return true;
}

void ModifyLogStore::noteRuntimePollApplied(qint64 version)
{
    m_loadedVersion = version;
    m_persistedVersion = version;
    m_runtimeLoads += 1;
}

void ModifyLogStore::noteRuntimePollFailed(const QString &error, qint64 nowMs)
{
    fail(error, nowMs);
}

bool ModifyLogStore::load(dbmodify::ModifyServer *server, qint64 nowMs)
{
    dbmodify::VersionSyncSnapshot snapshot;
    bool hasData = false;
    if (!readInitialSnapshot(nowMs, &snapshot, &hasData)) {
        return false;
    }
    if (!hasData) {
        return true;
    }
    if (server->currentVersion() >= snapshot.currentVersion) {
        markLoadApplied(snapshot.currentVersion, snapshot.currentVersion);
        return true;
    }
    const dbmodify::ApplyResult result = server->applySync(snapshot);
    if (!result.ok) {
        markLoadDisabled(result.message);
        return true;
    }
    markLoadApplied(result.version, result.version);
    return true;
}

bool ModifyLogStore::poll(dbmodify::ModifyServer *server, qint64 nowMs)
{
    const qint64 current = server->currentVersion();
    dbmodify::VersionSyncSnapshot snapshot;
    bool hasNew = false;
    if (!readNewVersions(current, nowMs, &snapshot, &hasNew)) {
        return false;
    }
    if (!hasNew) {
        return true;
    }
    const dbmodify::ApplyResult result = server->applySync(snapshot);
    if (!result.ok) {
        noteRuntimePollFailed(QStringLiteral("库里新的改库版本 %1 到 %2 无法装入：%3")
                                  .arg(current + 1)
                                  .arg(snapshot.currentVersion)
                                  .arg(result.message),
                              nowMs);
        return false;
    }
    noteRuntimePollApplied(result.version);
    return true;
}

bool ModifyLogStore::currentMaxVersion(qint64 *maxVersion, QString *error)
{
    QList<DbRow> rows;
    if (!m_db->queryRows(QStringLiteral("SELECT MAX(\"UPDATEDBVERSION\") FROM \"RTMODIFYONLINE\""),
                        QList<DbParam>(), &rows, error)) {
        return false;
    }
    *maxVersion = (rows.isEmpty() || rows.at(0).isEmpty()) ? 0 : rows.at(0).at(0).toInteger();
    return true;
}

bool ModifyLogStore::writeSnapshotRows(const dbmodify::VersionSyncSnapshot &snapshot,
                                       QString *error)
{
    QList<DbParam> params;
    const QString slot = m_dialect.dateSlot();
    const QString insertIndex = QStringLiteral(
        "INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", \"MODIFYTIME\", \"MODIFYCONTENT\", "
        "\"SAVEHISTORY\", \"MODIFYUSER\", \"SAVEUSER\", \"INDEXTYPE\") "
        "VALUES (?, ?, %1, ?, ?, ?, ?, ?)").arg(slot);
    for (int i = 0; i < snapshot.indexLogs.size(); ++i) {
        const dbmodify::CfgModifyIndexLogRow &row = snapshot.indexLogs.at(i);
        params.clear();
        params << DbParam::integerParam(row.id) << DbParam::integerParam(row.indexId)
               << dateParam(row.modifyTime) << textParam(row.modifyContent)
               << DbParam::integerParam(row.saveHistory) << DbParam::text(row.modifyUser)
               << DbParam::text(row.saveUser) << DbParam::integerParam(row.indexType);
        if (!m_db->execParams(insertIndex, params, error)) {
            return false;
        }
    }
    const QString insertLog = QStringLiteral(
        "INSERT INTO \"CFGMODIFYLOG\" (\"ID\", \"INDEXID\", \"TABLETYPE\", \"RECORDID\", "
        "\"CONTENTBEFORE\", \"CONTENTAFTER\", \"RES\") VALUES (?, ?, ?, ?, ?, ?, ?)");
    for (int i = 0; i < snapshot.modifyLogs.size(); ++i) {
        const dbmodify::CfgModifyLogRow &row = snapshot.modifyLogs.at(i);
        params.clear();
        params << DbParam::integerParam(row.id) << DbParam::integerParam(row.indexId)
               << DbParam::integerParam(row.tableType) << DbParam::integerParam(row.recordId)
               << textParam(row.contentBefore) << textParam(row.contentAfter)
               << textParam(row.res);
        if (!m_db->execParams(insertLog, params, error)) {
            return false;
        }
    }
    // RTMODIFYONLINE 最后写：它的最大 UPDATEDBVERSION 就是「库里已有的版本」，旧驱动写到一半时
    // 前两张表的残行由下次的删除清掉。
    const QString insertOnline = QStringLiteral(
        "INSERT INTO \"RTMODIFYONLINE\" (\"ID\", \"TABLETYPE\", \"TABLENAME\", \"RECORDID\", "
        "\"MODIFYTIME\", \"UPDATEDBVERSION\", \"MODIFYTYPE\", \"DBTYPE\") "
        "VALUES (?, ?, ?, ?, %1, ?, ?, ?)").arg(slot);
    for (int i = 0; i < snapshot.onlineRows.size(); ++i) {
        const dbmodify::RtModifyOnlineRow &row = snapshot.onlineRows.at(i);
        params.clear();
        params << DbParam::integerParam(row.id) << DbParam::integerParam(row.tableType)
               << textParam(row.tableName) << DbParam::integerParam(row.recordId)
               << dateParam(row.modifyTime) << DbParam::integerParam(row.updateDbVersion)
               << DbParam::integerParam(row.modifyType) << DbParam::integerParam(row.dbType);
        if (!m_db->execParams(insertOnline, params, error)) {
            return false;
        }
    }
    // DBMODIFYVERSION 与 TABLEMODIFYTIME 是当前值：按行号删掉再插入。
    if (!snapshot.dbModifyVersion.isNull) {
        const dbmodify::DbModifyVersionRow &row = snapshot.dbModifyVersion.value;
        params.clear();
        params << DbParam::integerParam(row.id);
        if (!m_db->execParams(QStringLiteral("DELETE FROM \"DBMODIFYVERSION\" WHERE \"ID\" = ?"),
                             params, error)) {
            return false;
        }
        params << integerParam(row.modifyFlag) << dateParam(row.dbVersion)
               << integerParam(row.modifyResult);
        if (!m_db->execParams(QStringLiteral("INSERT INTO \"DBMODIFYVERSION\" (\"ID\", "
                                            "\"MODIFYFLAG\", \"DBVERSION\", \"MODIFYRESULT\") "
                                            "VALUES (?, ?, %1, ?)")
                                 .arg(slot),
                             params, error)) {
            return false;
        }
    }
    for (int i = 0; i < snapshot.tableModifyTimes.size(); ++i) {
        const dbmodify::TableModifyTimeRow &row = snapshot.tableModifyTimes.at(i);
        params.clear();
        params << DbParam::integerParam(row.tableId);
        if (!m_db->execParams(QStringLiteral("DELETE FROM \"TABLEMODIFYTIME\" WHERE \"TABLEID\" = ?"),
                             params, error)) {
            return false;
        }
        params << textParam(row.tableName) << dateParam(row.modifyTime);
        if (!m_db->execParams(QStringLiteral("INSERT INTO \"TABLEMODIFYTIME\" (\"TABLEID\", "
                                            "\"TABLENAME\", \"MODIFYTIME\") VALUES (?, ?, %1)")
                                 .arg(slot),
                             params, error)) {
            return false;
        }
    }
    return true;
}

bool ModifyLogStore::writeVersions(const dbmodify::ModifyServer &server, qint64 target,
                                   QString *error)
{
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(error)) {
        return false;
    }
    qint64 written = 0;
    if (!currentMaxVersion(&written, error)) {
        return false;
    }
    if (written >= target) {
        // 共用一个库：对端已经写过这些版本。
        return !transactional || transaction.commit(error);
    }
    QList<DbParam> params;
    if (!transactional) {
        // 旧驱动逐条自动提交：上次写到一半留下的残行先删掉，重写不重复。
        params << DbParam::integerParam(written);
        if (!m_db->execParams(QStringLiteral("DELETE FROM \"CFGMODIFYINDEXLOG\" WHERE \"INDEXID\" > ?"),
                             params, error)
            || !m_db->execParams(QStringLiteral("DELETE FROM \"CFGMODIFYLOG\" WHERE \"INDEXID\" > ?"),
                                params, error)) {
            return false;
        }
    }
    const dbmodify::SyncResult part = server.syncAfter(written);
    if (!part.ok) {
        if (error != nullptr) {
            *error = part.message;
        }
        return false;
    }
    if (!writeSnapshotRows(part.snapshot, error)) {
        return false;
    }
    return !transactional || transaction.commit(error);
}

ModifyLogStore::FlushOutcome ModifyLogStore::flushDelta(const dbmodify::VersionSyncSnapshot &delta,
                                                        qint64 nowMs)
{
    if (!m_enabled || m_disabled || !m_loaded) {
        return FlushOutcome::NoOp;
    }
    if (delta.currentVersion <= m_persistedVersion) {
        return FlushOutcome::NoOp;
    }
    if (nowMs < m_retryAfterMs) {
        return FlushOutcome::RetryLater;
    }
    QElapsedTimer clock;
    clock.start();
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return FlushOutcome::RetryLater;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(&error)) {
        fail(error, nowMs);
        return FlushOutcome::RetryLater;
    }
    qint64 written = 0;
    if (!currentMaxVersion(&written, &error)) {
        fail(error, nowMs);
        return FlushOutcome::RetryLater;
    }
    if (written < delta.sinceVersion) {
        // 本地库落后于增量起点，回退全量原子覆写。
        if (transactional) {
            transaction.rollback(nullptr);
        }
        return FlushOutcome::ConflictNeedRewrite;
    }
    if (written >= delta.currentVersion) {
        // 核对库内已写版本是否与当前权威增量完全一致（共用库场景一致；同版号并发冲突或备机残余更高版号则不一致）。
        dbmodify::VersionSyncSnapshot dbPart;
        if (!readLog(delta.sinceVersion, delta.currentVersion, &dbPart, &error)) {
            fail(error, nowMs);
            return FlushOutcome::RetryLater;
        }
        if (written > delta.currentVersion || !snapshotsMatch(dbPart, delta)) {
            if (transactional) {
                transaction.rollback(nullptr);
            }
            return FlushOutcome::ConflictNeedRewrite;
        }
        if (transactional && !transaction.commit(&error)) {
            fail(error, nowMs);
            return FlushOutcome::RetryLater;
        }
        m_lastFlushUs = clock.nsecsElapsed() / 1000;
        m_persistedVersion = delta.currentVersion;
        return FlushOutcome::Written;
    }
    if (written > delta.sinceVersion) {
        dbmodify::VersionSyncSnapshot dbOverlap;
        if (!readLog(delta.sinceVersion, written, &dbOverlap, &error)) {
            fail(error, nowMs);
            return FlushOutcome::RetryLater;
        }
        const dbmodify::VersionSyncSnapshot expectedOverlap
            = filterSnapshotRange(delta, delta.sinceVersion, written);
        if (!snapshotsMatch(dbOverlap, expectedOverlap)) {
            if (transactional) {
                transaction.rollback(nullptr);
            }
            return FlushOutcome::ConflictNeedRewrite;
        }
    }
    if (!transactional) {
        QList<DbParam> params;
        params << DbParam::integerParam(written);
        if (!m_db->execParams(
                QStringLiteral("DELETE FROM \"CFGMODIFYINDEXLOG\" WHERE \"INDEXID\" > ?"), params,
                &error)
            || !m_db->execParams(
                   QStringLiteral("DELETE FROM \"CFGMODIFYLOG\" WHERE \"INDEXID\" > ?"), params,
                   &error)) {
            fail(error, nowMs);
            return FlushOutcome::RetryLater;
        }
    }
    const dbmodify::VersionSyncSnapshot toWrite = (written > delta.sinceVersion)
        ? filterSnapshotRange(delta, written, delta.currentVersion)
        : delta;
    if (!writeSnapshotRows(toWrite, &error)
        || (transactional && !transaction.commit(&error))) {
        fail(error, nowMs);
        return FlushOutcome::RetryLater;
    }
    m_lastFlushUs = clock.nsecsElapsed() / 1000;
    m_persistedVersion = delta.currentVersion;
    m_writes += 1;
    m_lastError.clear();
    return FlushOutcome::Written;
}

bool ModifyLogStore::rewriteSnapshot(const dbmodify::VersionSyncSnapshot &full, qint64 nowMs)
{
    if (!m_enabled || m_disabled || !m_loaded) {
        return true;
    }
    if (full.sinceVersion != 0) {
        fail(QStringLiteral("全量覆写快照的 sinceVersion 必须为 0"), nowMs);
        return false;
    }
    if (nowMs < m_retryAfterMs) {
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    QString error;
    if (!connect(&error)) {
        fail(error, nowMs);
        return false;
    }
    const bool transactional = m_db->supportsTransactions();
    arp::db::Transaction transaction(m_db);
    if (transactional && !transaction.begin(&error)) {
        fail(error, nowMs);
        return false;
    }
    const QList<DbParam> none;
    if (!m_db->execParams(QStringLiteral("DELETE FROM \"RTMODIFYONLINE\""), none, &error)
        || !m_db->execParams(QStringLiteral("DELETE FROM \"CFGMODIFYLOG\""), none, &error)
        || !m_db->execParams(QStringLiteral("DELETE FROM \"CFGMODIFYINDEXLOG\""), none, &error)
        || !m_db->execParams(QStringLiteral("DELETE FROM \"DBMODIFYVERSION\""), none, &error)
        || !m_db->execParams(QStringLiteral("DELETE FROM \"TABLEMODIFYTIME\""), none, &error)) {
        fail(error, nowMs);
        return false;
    }
    if (full.currentVersion > 0 && !writeSnapshotRows(full, &error)) {
        fail(error, nowMs);
        return false;
    }
    if (transactional && !transaction.commit(&error)) {
        fail(error, nowMs);
        return false;
    }
    m_lastFlushUs = clock.nsecsElapsed() / 1000;
    m_persistedVersion = full.currentVersion;
    m_writes += 1;
    m_lastError.clear();
    return true;
}

bool ModifyLogStore::flush(const dbmodify::ModifyServer &server, qint64 nowMs)
{
    if (!m_enabled || m_disabled || !m_loaded) {
        return true;
    }
    const qint64 target = server.currentVersion();
    if (target <= m_persistedVersion) {
        return true;
    }
    if (nowMs < m_retryAfterMs) {
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    QString error;
    if (!connect(&error) || !writeVersions(server, target, &error)) {
        fail(error, nowMs);
        return false;
    }
    m_lastFlushUs = clock.nsecsElapsed() / 1000;
    m_persistedVersion = target;
    m_writes += 1;
    return true;
}

}  // namespace standby
}  // namespace arp
