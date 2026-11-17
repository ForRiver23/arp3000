#include "import_db_backend.h"
#include "import_allowed_tables.h"
#include "import_translate.h"

#include "arp/db/database.h"

#include <QList>
#include <QStringList>
#include <QVariant>

namespace arp {
namespace import {

namespace {

/* 表名和列名只允许字母、数字、下划线，拼进语句前先检查。 */
bool isSafeIdentifier(const QString &name)
{
    if (name.isEmpty()) {
        return false;
    }
    for (int i = 0; i < name.size(); ++i) {
        const QChar c = name.at(i);
        const bool ok = (c >= QLatin1Char('A') && c <= QLatin1Char('Z'))
            || (c >= QLatin1Char('a') && c <= QLatin1Char('z'))
            || (c >= QLatin1Char('0') && c <= QLatin1Char('9'))
            || c == QLatin1Char('_');
        if (!ok) {
            return false;
        }
    }
    return true;
}

/* 标识符一律双引号，四种库都认（MySQL 的驱动会话开了 ANSI_QUOTES，arp/db/sql_dialect.h）。 */
QString quoted(const QString &name)
{
    return arp::db::SqlDialect::quote(name);
}

/* 按值的类型选绑定：整数、浮点、字节原样绑定，其余当文本。空值绑定 NULL。 */
DbParam paramOf(const QVariant &value)
{
    if (!value.isValid() || value.isNull()) {
        return DbParam::nullParam();
    }
    switch (value.type()) {
    case QVariant::Bool:
    case QVariant::Int:
    case QVariant::UInt:
    case QVariant::LongLong:
    case QVariant::ULongLong:
        return DbParam::integerParam(value.toLongLong());
    case QVariant::Double:
        return DbParam::realParam(value.toDouble());
    case QVariant::ByteArray:
        return DbParam::bytes(value.toByteArray());
    default:
        return DbParam::text(value.toString());
    }
}

/*
 * 旧驱动（arp_db 接口第 2 版，没有事务接口）才自己发语句：开始事务的语句随驱动不同，Oracle、达梦不发。
 * 第 3 版的驱动走 Database 的事务接口：Qt 的 Oracle、达梦驱动每条语句自动提交，发 COMMIT、ROLLBACK
 * 语句并不能把一批导入合成一个事务，只有驱动接口能关掉自动提交。
 */
QString beginSql(const arp::db::Database *db)
{
    const arp::db::SqlDialect::Kind kind = db->dialect().kind();
    if (kind == arp::db::SqlDialect::Kind::Sqlite) {
        return QLatin1String("BEGIN");
    }
    if (kind == arp::db::SqlDialect::Kind::MySql) {
        return QLatin1String("START TRANSACTION");
    }
    return QString();
}

/* 结束事务：有事务接口时用接口，否则发 COMMIT 或 ROLLBACK 语句。 */
bool finishTransaction(arp::db::Database *db, bool commit, QString *errorMessage)
{
    if (db->supportsTransactions()) {
        return commit ? db->commitTransaction(errorMessage) : db->rollbackTransaction(errorMessage);
    }
    return db->exec(QLatin1String(commit ? "COMMIT" : "ROLLBACK"), errorMessage);
}

} // namespace

ImportDbBackend::ImportDbBackend()
    : m_kind(ImportDbBackendKind::Memory)
    , m_open(false)
    , m_memory(new ImportMemoryDb())
    , m_arpDb(0)
    , m_arpTransaction(false)
{
}

ImportDbBackend::~ImportDbBackend()
{
    close();
}

ImportDbBackendKind ImportDbBackend::kind() const
{
    return m_kind;
}

bool ImportDbBackend::isOpen() const
{
    return m_open;
}

bool ImportDbBackend::openMemory(QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    close();
    m_kind = ImportDbBackendKind::Memory;
    m_memory.reset(new ImportMemoryDb());
    m_open = true;
    return true;
}

bool ImportDbBackend::openArpDb(arp::db::Database *db, QString *errorMessage)
{
    if (db == 0 || !db->isOpen()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("数据库未连接");
        }
        return false;
    }
    close();
    m_kind = ImportDbBackendKind::ArpDb;
    m_arpDb = db;
    m_open = true;
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

void ImportDbBackend::close()
{
    if (m_arpTransaction && m_arpDb != 0) {
        QString ignored;
        finishTransaction(m_arpDb, false, &ignored);
    }
    m_arpTransaction = false;
    m_arpDb = 0;
    m_open = false;
    if (m_memory.isNull()) {
        m_memory.reset(new ImportMemoryDb());
    }
    m_kind = ImportDbBackendKind::Memory;
}

bool ImportDbBackend::beginTransaction(QString *errorMessage)
{
    m_written.clear();
    if (!m_open) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (m_kind == ImportDbBackendKind::ArpDb && m_arpDb != 0) {
        if (m_arpTransaction) {
            if (errorMessage != 0) {
                *errorMessage = importTr("事务已经开始");
            }
            return false;
        }
        if (m_arpDb->supportsTransactions()) {
            if (!m_arpDb->beginTransaction(errorMessage)) {
                return false;
            }
        } else {
            const QString sql = beginSql(m_arpDb);
            if (!sql.isEmpty() && !m_arpDb->exec(sql, errorMessage)) {
                return false;
            }
        }
        m_arpTransaction = true;
        return true;
    }
    return m_memory->beginTransaction();
}

bool ImportDbBackend::commit(QString *errorMessage)
{
    if (!m_open) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (m_kind == ImportDbBackendKind::ArpDb && m_arpDb != 0) {
        if (!m_arpTransaction) {
            if (errorMessage != 0) {
                *errorMessage = importTr("没有开始事务");
            }
            return false;
        }
        /* 提交失败时：驱动接口已回滚；旧驱动保留事务标记，调用方随后的 rollback 会发出 ROLLBACK。 */
        if (!finishTransaction(m_arpDb, true, errorMessage)) {
            if (m_arpDb->supportsTransactions()) {
                m_arpTransaction = false;
            }
            return false;
        }
        m_arpTransaction = false;
        return true;
    }
    return m_memory->commit();
}

void ImportDbBackend::rollback()
{
    if (m_kind == ImportDbBackendKind::ArpDb && m_arpDb != 0) {
        if (m_arpTransaction) {
            QString ignored;
            finishTransaction(m_arpDb, false, &ignored);
            m_arpTransaction = false;
        }
        return;
    }
    if (m_memory.isNull()) {
        return;
    }
    m_memory->rollback();
}

/* 同主键的行存在则 UPDATE，否则 INSERT；值全部走 v2 参数绑定。 */
bool ImportDbBackend::upsertArpDb(const ImportRow &row, QString *errorMessage)
{
    const QString table = QLatin1String(tableName(row.targetTable()));
    const QString pkName = QLatin1String(primaryKeyColumn(row.targetTable()));
    const QVariant pkValue = row.value(pkName);
    if (pkValue.toString().trimmed().isEmpty()) {
        if (errorMessage != 0) {
            *errorMessage = importTr("主键 %1 不能为空").arg(pkName);
        }
        return false;
    }
    const QStringList columns = row.columnNames();
    if (!isSafeIdentifier(table) || !isSafeIdentifier(pkName)) {
        if (errorMessage != 0) {
            *errorMessage = importTr("表名不能用于语句");
        }
        return false;
    }
    for (int i = 0; i < columns.size(); ++i) {
        if (!isSafeIdentifier(columns.at(i))) {
            if (errorMessage != 0) {
                *errorMessage = importTr("列名 %1 不能用于语句").arg(columns.at(i));
            }
            return false;
        }
    }

    QList<DbParam> probeParams;
    probeParams.append(paramOf(pkValue));
    QList<DbRow> found;
    const QString probeSql = QLatin1String("SELECT ") + quoted(pkName) + QLatin1String(" FROM ")
        + quoted(table) + QLatin1String(" WHERE ") + quoted(pkName) + QLatin1String(" = ?");
    if (!m_arpDb->queryRows(probeSql, probeParams, &found, errorMessage)) {
        return false;
    }

    QList<DbParam> params;
    QString sql;
    if (found.isEmpty()) {
        QStringList names;
        QStringList marks;
        for (int i = 0; i < columns.size(); ++i) {
            names.append(quoted(columns.at(i)));
            marks.append(QLatin1String("?"));
            params.append(paramOf(row.value(columns.at(i))));
        }
        sql = QLatin1String("INSERT INTO ") + quoted(table) + QLatin1String(" (") + names.join(QLatin1String(", "))
            + QLatin1String(") VALUES (") + marks.join(QLatin1String(", ")) + QLatin1String(")");
    } else {
        QStringList assigns;
        for (int i = 0; i < columns.size(); ++i) {
            if (columns.at(i) == pkName) {
                continue;
            }
            assigns.append(quoted(columns.at(i)) + QLatin1String(" = ?"));
            params.append(paramOf(row.value(columns.at(i))));
        }
        if (assigns.isEmpty()) {
            return true;
        }
        params.append(paramOf(pkValue));
        m_written.append(WrittenRow{row.targetTable(), pkValue.toLongLong(), false});
        sql = QLatin1String("UPDATE ") + quoted(table) + QLatin1String(" SET ") + assigns.join(QLatin1String(", "))
            + QLatin1String(" WHERE ") + quoted(pkName) + QLatin1String(" = ?");
    }
    if (found.isEmpty()) {
        m_written.append(WrittenRow{row.targetTable(), pkValue.toLongLong(), true});
    }
    return m_arpDb->execParams(sql, params, errorMessage);
}

bool ImportDbBackend::maxKey(AllowedTable table, qint64 *out, QString *errorMessage)
{
    *out = 0;
    const QString name = QLatin1String(tableName(table));
    const QString key = QLatin1String(primaryKeyColumn(table));
    if (m_kind == ImportDbBackendKind::ArpDb && m_arpDb != 0) {
        QList<DbRow> rows;
        if (!m_arpDb->queryRows(QLatin1String("SELECT MAX(") + quoted(key) + QLatin1String(") FROM ")
                                    + quoted(name),
                                QList<DbParam>(), &rows, errorMessage)) {
            return false;
        }
        if (!rows.isEmpty() && !rows.first().isEmpty() && !rows.first().first().isNull()) {
            // 有的库把 NUMBER 的 MAX 读成「12.0」，按实数读再取整。
            *out = static_cast<qint64>(rows.first().first().text().toDouble());
        }
        return true;
    }
    if (m_memory.isNull()) {
        return true;
    }
    const QList<ImportRow> rows = m_memory->rows(table);
    for (int i = 0; i < rows.size(); ++i) {
        *out = qMax(*out, rows.at(i).value(key).toLongLong());
    }
    return true;
}

QList<ImportDbBackend::WrittenRow> ImportDbBackend::writtenRows() const
{
    return m_written;
}

arp::db::Database *ImportDbBackend::arpDb() const
{
    return m_kind == ImportDbBackendKind::ArpDb ? m_arpDb : nullptr;
}

bool ImportDbBackend::upsertRow(const ImportRow &row, QString *errorMessage)
{
    if (!m_open) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (m_kind == ImportDbBackendKind::ArpDb && m_arpDb != 0) {
        return upsertArpDb(row, errorMessage);
    }
    return m_memory->upsertRow(row, errorMessage);
}

ImportMemoryDb *ImportDbBackend::memoryDb()
{
    return m_memory.data();
}

ImportDbBackend *ImportDbBackend::createDefault(QString *errorMessage)
{
    ImportDbBackend *backend = new ImportDbBackend();
    if (!backend->openMemory(errorMessage)) {
        delete backend;
        return 0;
    }
    return backend;
}

} // namespace import
} // namespace arp
