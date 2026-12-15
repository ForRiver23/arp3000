#include "arp/operate/online_modify.h"

#include "arp/db/database.h"
#include "arp/db/transaction.h"
#include "arp/standby/column_values.h"

#include <QDateTime>
#include <QList>
#include <QTime>

namespace arp {
namespace operate {

namespace {

// 列宽来自 oracle_structure.sql（VARCHAR2 按字符数计，与 dbmodify 的校验一致）。
const int kSummaryChars = 80;
const int kUserChars = 80;
const int kContentChars = 1024;

// DBMODIFYVERSION 只维护一行，行号同节点的内存日志。
const qint64 kVersionRowId = 1;

const char *const kTableNames[] = {
#include "table_types.inc"
};

bool fail(QString *error, const QString &message)
{
    if (error != nullptr) {
        *error = message;
    }
    return false;
}

// 日期参数的写法按库（arp/db/sql_dialect.h：Oracle、达梦用 TO_DATE，其余直接收文本）。
QString dateSlot(const db::Database &db)
{
    return db.dialect().dateSlot();
}

// 空串按 Oracle 的习惯写 NULL。
DbParam optionalText(const QString &value)
{
    return value.isEmpty() ? DbParam::nullParam() : DbParam::text(value);
}

// 一个整数的最大值；表空时是 0。统一用 DbValue::toInteger 兼容 MySQL DECIMAL(38,10)。
bool maxOf(db::Database *db, const QString &sql, qint64 *out, QString *error)
{
    QList<DbRow> rows;
    if (!db->queryRows(sql, QList<DbParam>(), &rows, error)) {
        return false;
    }
    *out = 0;
    if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
        *out = rows.first().first().toInteger(0);
    }
    return true;
}

// 新版本号与三张日志表的下一个 ID。版本号取三处的最大值，库里有旧写法留下的行也不撞号。
struct Head {
    qint64 version;
    qint64 indexId;
    qint64 logId;
    qint64 onlineId;
};

bool readHead(db::Database *db, Head *head, QString *error)
{
    qint64 online = 0;
    qint64 indexed = 0;
    qint64 logged = 0;
    if (!maxOf(db, QStringLiteral("SELECT MAX(\"UPDATEDBVERSION\") FROM \"RTMODIFYONLINE\""), &online, error)
        || !maxOf(db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYINDEXLOG\""), &indexed, error)
        || !maxOf(db, QStringLiteral("SELECT MAX(\"INDEXID\") FROM \"CFGMODIFYLOG\""), &logged, error)
        || !maxOf(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"CFGMODIFYINDEXLOG\""), &head->indexId, error)
        || !maxOf(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"CFGMODIFYLOG\""), &head->logId, error)
        || !maxOf(db, QStringLiteral("SELECT MAX(\"ID\") FROM \"RTMODIFYONLINE\""), &head->onlineId, error)) {
        return false;
    }
    head->version = qMax(online, qMax(indexed, logged)) + 1;
    head->indexId += 1;
    head->logId += 1;
    head->onlineId += 1;
    return true;
}

// 提交时刻截到秒（Oracle DATE）。
QDateTime commitTime()
{
    const QDateTime now = QDateTime::currentDateTime();
    const QTime clock = now.time();
    return QDateTime(now.date(), QTime(clock.hour(), clock.minute(), clock.second()));
}

} // namespace

OnlineModifyChange::OnlineModifyChange()
    : recordId(0),
      modifyType(OnlineModifyUpdate)
{
}

OnlineModifyChange OnlineModifyChange::insert(const QString &tableName, qint64 recordId)
{
    OnlineModifyChange change;
    change.tableName = tableName;
    change.recordId = recordId;
    change.modifyType = OnlineModifyInsert;
    return change;
}

OnlineModifyChange OnlineModifyChange::update(const QString &tableName, qint64 recordId)
{
    OnlineModifyChange change = insert(tableName, recordId);
    change.modifyType = OnlineModifyUpdate;
    return change;
}

OnlineModifyChange OnlineModifyChange::remove(const QString &tableName, qint64 recordId)
{
    OnlineModifyChange change = insert(tableName, recordId);
    change.modifyType = OnlineModifyDelete;
    return change;
}

OnlineModifyRequest::OnlineModifyRequest()
    : source(OnlineModifySourceDbConfig),
      saveHistory(true)
{
}

qint64 tableTypeOf(const QString &tableName)
{
    const int count = int(sizeof(kTableNames) / sizeof(kTableNames[0]));
    for (int i = 0; i < count; ++i) {
        if (tableName == QString::fromUtf8(kTableNames[i])) {
            return i + 1;
        }
    }
    return 0;
}

QVector<QString> knownTableNames()
{
    QVector<QString> names;
    const int count = int(sizeof(kTableNames) / sizeof(kTableNames[0]));
    names.reserve(count);
    for (int i = 0; i < count; ++i) {
        names.append(QString::fromUtf8(kTableNames[i]));
    }
    return names;
}

OnlineModifyLog::OnlineModifyLog(db::Database *db)
    : m_db(db)
{
}

bool OnlineModifyLog::commit(const OnlineModifyRequest &request, qint64 *version, QString *error)
{
    return commit(request, std::function<bool(QString *)>(), version, error);
}

bool OnlineModifyLog::commit(const OnlineModifyRequest &request,
                             const std::function<bool(QString *)> &apply, qint64 *version,
                             QString *error)
{
    if (!validate(request, error)) {
        return false;
    }
    // 调用方已经开了事务：不另开，记录随调用方的事务提交或回滚。
    const bool own = m_db->supportsTransactions() && !m_db->inTransaction();
    const bool transactional = m_db->supportsTransactions();
    db::Transaction transaction(m_db);
    if (own && !transaction.begin(error)) {
        return false;
    }
    // 失败时离开作用域，事务守卫回滚数据改动和已写的记录。
    if (apply && !apply(error)) {
        return false;
    }
    qint64 written = 0;
    if (!writeRecords(request, &written, error)) {
        if (!transactional && error != nullptr) {
            *error = tr("%1（这个数据库驱动不支持事务，已写的部分没有撤销）").arg(*error);
        }
        return false;
    }
    if (own && !transaction.commit(error)) {
        return false;
    }
    if (version != nullptr) {
        *version = written;
    }
    return true;
}

bool OnlineModifyLog::validate(const OnlineModifyRequest &request, QString *error) const
{
    if (m_db == nullptr || !m_db->isOpen()) {
        return fail(error, tr("配置库没有打开"));
    }
    if (request.changes.isEmpty()) {
        return fail(error, tr("没有改动，不记版本"));
    }
    if (request.modifyUser.trimmed().isEmpty() || request.saveUser.trimmed().isEmpty()) {
        return fail(error, tr("修改人、保存人不能为空"));
    }
    if (request.modifyUser.size() > kUserChars || request.saveUser.size() > kUserChars) {
        return fail(error, tr("修改人、保存人超过 %1 字").arg(kUserChars));
    }
    for (int i = 0; i < request.changes.size(); ++i) {
        const OnlineModifyChange &change = request.changes.at(i);
        if (tableTypeOf(change.tableName) == 0) {
            return fail(error, tr("第 %1 条改动的表不认识").arg(i + 1));
        }
        if (change.modifyType < OnlineModifyInsert || change.modifyType > OnlineModifyDelete) {
            return fail(error, tr("第 %1 条改动的类别不对").arg(i + 1));
        }
        if (change.contentBefore.size() > kContentChars || change.contentAfter.size() > kContentChars) {
            return fail(error, tr("第 %1 条改动的内容超过 %2 字").arg(i + 1).arg(kContentChars));
        }
    }
    return true;
}

// 五张表按节点装库的规则写：一个版本一行索引；每条改动一行明细、一行在线记录；
// 改过的表刷新修改时间；改库版本一行，标成已发布、成功。
bool OnlineModifyLog::writeRecords(const OnlineModifyRequest &request, qint64 *version,
                                   QString *error)
{
    Head head;
    if (!readHead(m_db, &head, error)) {
        return false;
    }
    const QString date = dateSlot(*m_db);
    const QString now = commitTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    QList<DbParam> params;
    params << DbParam::integerParam(head.indexId) << DbParam::integerParam(head.version)
           << DbParam::text(now) << optionalText(request.summary.left(kSummaryChars))
           << DbParam::integerParam(request.saveHistory ? 1 : 0)
           << DbParam::text(request.modifyUser.trimmed()) << DbParam::text(request.saveUser.trimmed())
           << DbParam::integerParam(request.source);
    if (!m_db->execParams(QStringLiteral("INSERT INTO \"CFGMODIFYINDEXLOG\" (\"ID\", \"INDEXID\", "
                                         "\"MODIFYTIME\", \"MODIFYCONTENT\", \"SAVEHISTORY\", "
                                         "\"MODIFYUSER\", \"SAVEUSER\", \"INDEXTYPE\") "
                                         "VALUES (?, ?, %1, ?, ?, ?, ?, ?)")
                              .arg(date),
                          params, error)) {
        return false;
    }
    QVector<QString> tables;
    for (int i = 0; i < request.changes.size(); ++i) {
        const OnlineModifyChange &change = request.changes.at(i);
        const qint64 tableType = tableTypeOf(change.tableName);
        params.clear();
        params << DbParam::integerParam(head.logId + i) << DbParam::integerParam(head.version)
               << DbParam::integerParam(tableType) << DbParam::integerParam(change.recordId)
               << optionalText(change.contentBefore) << optionalText(change.contentAfter)
               << DbParam::nullParam();
        if (!m_db->execParams(QStringLiteral("INSERT INTO \"CFGMODIFYLOG\" (\"ID\", \"INDEXID\", "
                                             "\"TABLETYPE\", \"RECORDID\", \"CONTENTBEFORE\", "
                                             "\"CONTENTAFTER\", \"RES\") "
                                             "VALUES (?, ?, ?, ?, ?, ?, ?)"),
                              params, error)) {
            return false;
        }
        // DBTYPE 原系统含义未知，暂写 0。
        params.clear();
        params << DbParam::integerParam(head.onlineId + i) << DbParam::integerParam(tableType)
               << DbParam::text(change.tableName) << DbParam::integerParam(change.recordId)
               << DbParam::text(now) << DbParam::integerParam(head.version)
               << DbParam::integerParam(change.modifyType) << DbParam::integerParam(0);
        if (!m_db->execParams(QStringLiteral("INSERT INTO \"RTMODIFYONLINE\" (\"ID\", \"TABLETYPE\", "
                                             "\"TABLENAME\", \"RECORDID\", \"MODIFYTIME\", "
                                             "\"UPDATEDBVERSION\", \"MODIFYTYPE\", \"DBTYPE\") "
                                             "VALUES (?, ?, ?, ?, %1, ?, ?, ?)")
                                  .arg(date),
                              params, error)) {
            return false;
        }
        if (!tables.contains(change.tableName)) {
            tables.append(change.tableName);
        }
    }
    for (int i = 0; i < tables.size(); ++i) {
        params.clear();
        params << DbParam::integerParam(tableTypeOf(tables.at(i)));
        if (!m_db->execParams(QStringLiteral("DELETE FROM \"TABLEMODIFYTIME\" WHERE \"TABLEID\" = ?"),
                              params, error)) {
            return false;
        }
        params << DbParam::text(tables.at(i)) << DbParam::text(now);
        if (!m_db->execParams(QStringLiteral("INSERT INTO \"TABLEMODIFYTIME\" (\"TABLEID\", "
                                             "\"TABLENAME\", \"MODIFYTIME\") VALUES (?, ?, %1)")
                                  .arg(date),
                              params, error)) {
            return false;
        }
    }
    params.clear();
    params << DbParam::integerParam(kVersionRowId);
    if (!m_db->execParams(QStringLiteral("DELETE FROM \"DBMODIFYVERSION\" WHERE \"ID\" = ?"),
                          params, error)) {
        return false;
    }
    params << DbParam::integerParam(standby::kModifyFlagPublished) << DbParam::text(now)
           << DbParam::integerParam(standby::kModifyResultSuccess);
    if (!m_db->execParams(QStringLiteral("INSERT INTO \"DBMODIFYVERSION\" (\"ID\", \"MODIFYFLAG\", "
                                         "\"DBVERSION\", \"MODIFYRESULT\") VALUES (?, ?, %1, ?)")
                              .arg(date),
                          params, error)) {
        return false;
    }
    *version = head.version;
    return true;
}

} // namespace operate
} // namespace arp
