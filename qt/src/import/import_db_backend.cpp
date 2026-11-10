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

QString quoted(const QString &name)
{
    return QLatin1Char('"') + name + QLatin1Char('"');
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

/* 开始事务的语句随驱动不同。Oracle、达梦这类驱动不需要显式开始，只发 COMMIT / ROLLBACK。 */
QString beginSql(const arp::db::Database *db)
{
    const QString driver = db->driver().toLower();
    if (driver == QLatin1String("sqlite")) {
        return QLatin1String("BEGIN");
    }
    if (driver == QLatin1String("mysql")) {
        return QLatin1String("START TRANSACTION");
    }
    return QString();
}

} // namespace

ImportDbBackend::ImportDbBackend()
    : kind_(ImportDbBackendKind::Memory)
    , open_(false)
    , memory_(new ImportMemoryDb())
    , arpDb_(0)
    , arpTransaction_(false)
{
}

ImportDbBackend::~ImportDbBackend()
{
    close();
}

ImportDbBackendKind ImportDbBackend::kind() const
{
    return kind_;
}

bool ImportDbBackend::isOpen() const
{
    return open_;
}

bool ImportDbBackend::openMemory(QString *errorMessage)
{
    Q_UNUSED(errorMessage);
    close();
    kind_ = ImportDbBackendKind::Memory;
    memory_.reset(new ImportMemoryDb());
    open_ = true;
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
    kind_ = ImportDbBackendKind::ArpDb;
    arpDb_ = db;
    open_ = true;
    if (errorMessage != 0) {
        errorMessage->clear();
    }
    return true;
}

void ImportDbBackend::close()
{
    if (arpTransaction_ && arpDb_ != 0) {
        QString ignored;
        arpDb_->exec(QLatin1String("ROLLBACK"), &ignored);
    }
    arpTransaction_ = false;
    arpDb_ = 0;
    open_ = false;
    if (memory_.isNull()) {
        memory_.reset(new ImportMemoryDb());
    }
    kind_ = ImportDbBackendKind::Memory;
}

bool ImportDbBackend::beginTransaction(QString *errorMessage)
{
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        if (arpTransaction_) {
            if (errorMessage != 0) {
                *errorMessage = importTr("事务已经开始");
            }
            return false;
        }
        const QString sql = beginSql(arpDb_);
        if (!sql.isEmpty() && !arpDb_->exec(sql, errorMessage)) {
            return false;
        }
        arpTransaction_ = true;
        return true;
    }
    return memory_->beginTransaction();
}

bool ImportDbBackend::commit(QString *errorMessage)
{
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        if (!arpTransaction_) {
            if (errorMessage != 0) {
                *errorMessage = importTr("没有开始事务");
            }
            return false;
        }
        /* 提交失败时保留事务标记，调用方随后的 rollback 会发出 ROLLBACK。 */
        if (!arpDb_->exec(QLatin1String("COMMIT"), errorMessage)) {
            return false;
        }
        arpTransaction_ = false;
        return true;
    }
    return memory_->commit();
}

void ImportDbBackend::rollback()
{
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        if (arpTransaction_) {
            QString ignored;
            arpDb_->exec(QLatin1String("ROLLBACK"), &ignored);
            arpTransaction_ = false;
        }
        return;
    }
    if (memory_.isNull()) {
        return;
    }
    memory_->rollback();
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
    if (!arpDb_->queryRows(probeSql, probeParams, &found, errorMessage)) {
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
        sql = QLatin1String("UPDATE ") + quoted(table) + QLatin1String(" SET ") + assigns.join(QLatin1String(", "))
            + QLatin1String(" WHERE ") + quoted(pkName) + QLatin1String(" = ?");
    }
    return arpDb_->execParams(sql, params, errorMessage);
}

bool ImportDbBackend::upsertRow(const ImportRow &row, QString *errorMessage)
{
    if (!open_) {
        if (errorMessage != 0) {
            *errorMessage = importTr("后端未打开");
        }
        return false;
    }
    if (kind_ == ImportDbBackendKind::ArpDb && arpDb_ != 0) {
        return upsertArpDb(row, errorMessage);
    }
    return memory_->upsertRow(row, errorMessage);
}

ImportMemoryDb *ImportDbBackend::memoryDb()
{
    return memory_.data();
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
