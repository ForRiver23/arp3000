#include "db_values.h"

#include <QDateTime>
#include <QObject>

#include <cmath>

namespace arp {
namespace report {

qint64 dbInteger(const DbValue &value)
{
    if (value.isInteger()) {
        return value.integer;
    }
    if (value.isReal()) {
        return std::isfinite(value.real) ? qRound64(value.real) : 0;
    }
    if (value.isNull()) {
        return 0;
    }
    const QString text = value.text().trimmed();
    bool ok = false;
    const qint64 integer = text.toLongLong(&ok);
    if (ok) {
        return integer;
    }
    const double real = text.toDouble(&ok);
    return ok && std::isfinite(real) ? qRound64(real) : 0;
}

double dbReal(const DbValue &value, bool *ok)
{
    double real = 0.0;
    const bool parsed = value.readReal(&real);
    if (ok != nullptr) {
        *ok = parsed;
    }
    return parsed ? real : 0.0;
}

QVariant dbVariant(const DbValue &value)
{
    if (value.isNull()) {
        return QVariant();
    }
    if (value.isBytes()) {
        return QVariant(value.bytes());
    }
    if (value.isInteger()) {
        return QVariant(static_cast<qlonglong>(value.integer));
    }
    if (value.isReal()) {
        return QVariant(value.real);
    }
    return QVariant(value.text());
}

DbParam dbParam(const QVariant &value)
{
    if (!value.isValid() || value.isNull()) {
        return DbParam::nullParam();
    }
    if (value.type() == QVariant::ByteArray) {
        return DbParam::bytes(value.toByteArray());
    }
    const QString text = value.toString();
    bool ok = false;
    const qint64 integer = text.toLongLong(&ok);
    if (ok) {
        return DbParam::integerParam(integer);
    }
    const double real = text.toDouble(&ok);
    if (ok) {
        return DbParam::realParam(real);
    }
    return DbParam::text(text);
}

QString dbName(const QString &name)
{
    // 标识符一律双引号，四种库都认（MySQL 的驱动会话开了 ANSI_QUOTES，arp/db/sql_dialect.h）。
    return arp::db::SqlDialect::quote(name);
}

QString dbNameList(const QStringList &names)
{
    QStringList quoted;
    for (int i = 0; i < names.size(); ++i) {
        quoted.append(dbName(names.at(i)));
    }
    return quoted.join(QStringLiteral(", "));
}

QString dbPlaceholders(int count)
{
    QStringList marks;
    for (int i = 0; i < count; ++i) {
        marks.append(QStringLiteral("?"));
    }
    return marks.join(QStringLiteral(", "));
}

QString dbDateSlot(arp::db::Database *db)
{
    return db->dialect().dateSlot();
}

DbParam dbDateParam(qint64 ms)
{
    return DbParam::text(QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
}

qint64 dbDateMs(const DbValue &value)
{
    const QDateTime when = arp::db::SqlDialect::dateOf(value);
    return when.isValid() ? when.toMSecsSinceEpoch() : 0;
}

bool dbReady(arp::db::Database *db, QString *error)
{
    if (db == nullptr || !db->isOpen()) {
        if (error != nullptr) {
            *error = QObject::tr("没有连接配置库。");
        }
        return false;
    }
    return true;
}

bool dbNextId(arp::db::Database *db, const QStringList &tables, const QString &column, qint64 *next,
              QString *error)
{
    qint64 maxId = 0;
    for (int i = 0; i < tables.size(); ++i) {
        QList<DbRow> rows;
        if (!db->queryRows(QStringLiteral("SELECT MAX(%1) FROM %2").arg(dbName(column), dbName(tables.at(i))),
                           QList<DbParam>(), &rows, error)) {
            return false;
        }
        if (!rows.isEmpty() && !rows.at(0).isEmpty()) {
            maxId = qMax(maxId, dbInteger(rows.at(0).at(0)));
        }
    }
    *next = maxId + 1;
    return true;
}

} // namespace report
} // namespace arp
