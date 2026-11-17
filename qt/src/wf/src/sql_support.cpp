#include "sql_support.h"

#include <QList>
#include <QTime>

namespace arp {
namespace wf {
namespace sql {

/* 日期的写法、读法都转调 arp_db 的公共方言（arp/db/sql_dialect.h），这里不再自己分库。 */

QString dateSlot(const db::Database &db) { return db.dialect().dateSlot(); }

QString dateColumn(const db::Database &db, const char *column) {
    return db.dialect().dateText(QString::fromLatin1(column));
}

QDateTime nowToSecond() {
    const QDateTime now = QDateTime::currentDateTime();
    return QDateTime(now.date(),
                     QTime(now.time().hour(), now.time().minute(), now.time().second()));
}

DbParam dateParam(const QDateTime &when) { return db::SqlDialect::dateParam(when); }

DbParam textParam(const QString &text) {
    return text.isEmpty() ? DbParam::nullParam() : DbParam::text(text);
}

DbParam integerParam(qint64 value) { return DbParam::integerParam(value); }

qint64 integerOf(const DbValue &cell) {
    if (cell.isNull()) {
        return 0;
    }
    const QString text = cell.text().trimmed();
    bool ok = false;
    const qint64 value = text.toLongLong(&ok);
    return ok ? value : static_cast<qint64>(text.toDouble());
}

QString textOf(const DbValue &cell) { return cell.isNull() ? QString() : cell.text(); }

QDateTime dateOf(const DbValue &cell) { return db::SqlDialect::dateOf(cell); }

const DbValue &Cells::next() {
    static const DbValue kNull;
    if (m_at >= m_row.size()) {
        ++m_at;
        return kNull;
    }
    return m_row.at(m_at++);
}

bool maxOf(db::Database *db, const QString &table, const QString &column, qint64 *out,
           QString *error) {
    QList<DbRow> rows;
    const QString statement = QStringLiteral("SELECT MAX(%1) FROM %2").arg(column, table);
    if (!db->queryRows(statement, QList<DbParam>(), &rows, error)) {
        return false;
    }
    *out = 0;
    if (!rows.isEmpty() && !rows.first().isEmpty()) {
        *out = integerOf(rows.first().first());
    }
    return true;
}

Batch::Batch(db::Database *db) : m_db(db), m_transaction(db), m_used(false) {}

bool Batch::begin(QString *error) {
    if (!m_db->supportsTransactions()) {
        return true;
    }
    m_used = true;
    return m_transaction.begin(error);
}

bool Batch::commit(QString *error) { return m_used ? m_transaction.commit(error) : true; }

}  // namespace sql
}  // namespace wf
}  // namespace arp
