#include "arp/history/sql_dialect.h"

namespace arp {
namespace history {

SqlDialect::SqlDialect(const QString &driver) : m_driver(driver.toLower()) {}

bool SqlDialect::oracleLike() const {
    return m_driver == QLatin1String("oracle") || m_driver == QLatin1String("dameng");
}

QString SqlDialect::dateSlot() const {
    return oracleLike() ? QStringLiteral("TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')")
                        : QStringLiteral("?");
}

QString SqlDialect::paged(const QString &sql, int offset, int count) const {
    const int first = qMax(0, offset);
    const int size = qMax(0, count);
    if (oracleLike()) {
        return QStringLiteral(
                   "SELECT * FROM (SELECT PAGED_Q.*, ROWNUM PAGED_RN FROM (%1) PAGED_Q "
                   "WHERE ROWNUM <= %2) WHERE PAGED_RN > %3")
            .arg(sql)
            .arg(first + size)
            .arg(first);
    }
    return QStringLiteral("%1 LIMIT %2 OFFSET %3").arg(sql).arg(size).arg(first);
}

DbParam SqlDialect::dateParam(const QDateTime &time) {
    return DbParam::text(time.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
}

QDateTime SqlDialect::timeOf(const DbValue &value, qint64 msec) {
    if (value.isNull()) {
        return QDateTime();
    }
    const QString text = value.text().trimmed();
    QDateTime time = QDateTime::fromString(text, Qt::ISODate);
    if (!time.isValid()) {
        time = QDateTime::fromString(text, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    if (!time.isValid()) {
        time = QDateTime::fromString(text.left(19), QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    }
    return time.isValid() ? time.addMSecs(msec) : time;
}

QString SqlDialect::textOf(const DbValue &value) {
    return value.isNull() ? QString() : value.text();
}

qint64 SqlDialect::longOf(const DbValue &value, qint64 fallback) {
    if (value.isNull()) {
        return fallback;
    }
    bool ok = false;
    const qint64 number = value.text().toLongLong(&ok);
    if (ok) {
        return number;
    }
    const double real = value.text().toDouble(&ok);
    return ok ? static_cast<qint64>(real) : fallback;
}

double SqlDialect::doubleOf(const DbValue &value, bool *ok) {
    bool parsed = false;
    const double number = value.isNull() ? 0.0 : value.text().toDouble(&parsed);
    if (ok != nullptr) {
        *ok = parsed;
    }
    return parsed ? number : 0.0;
}

}  // namespace history
}  // namespace arp
