#include "sql_support.h"

#include <QList>
#include <QTime>

namespace arp {
namespace wf {
namespace sql {

namespace {

const char kDateFormat[] = "yyyy-MM-dd HH:mm:ss";

bool oracleLike(const db::Database &db) {
    const QString driver = db.driver().toLower();
    return driver == QLatin1String("oracle") || driver == QLatin1String("dameng");
}

}  // namespace

QString dateSlot(const db::Database &db) {
    return oracleLike(db) ? QStringLiteral("TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')")
                          : QStringLiteral("?");
}

QString dateColumn(const db::Database &db, const char *column) {
    const QString name = QString::fromLatin1(column);
    return oracleLike(db) ? QStringLiteral("TO_CHAR(%1, 'YYYY-MM-DD HH24:MI:SS')").arg(name) : name;
}

QDateTime nowToSecond() {
    const QDateTime now = QDateTime::currentDateTime();
    return QDateTime(now.date(),
                     QTime(now.time().hour(), now.time().minute(), now.time().second()));
}

DbParam dateParam(const QDateTime &when) {
    return when.isValid() ? DbParam::text(when.toString(QString::fromLatin1(kDateFormat)))
                          : DbParam::nullParam();
}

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

QDateTime dateOf(const DbValue &cell) {
    if (cell.isNull()) {
        return QDateTime();
    }
    QDateTime when = QDateTime::fromString(cell.text(), QString::fromLatin1(kDateFormat));
    if (!when.isValid()) {
        when = QDateTime::fromString(cell.text(), Qt::ISODate);
    }
    return when;
}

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
