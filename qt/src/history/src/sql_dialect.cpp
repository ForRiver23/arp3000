#include "arp/history/sql_dialect.h"

namespace arp {
namespace history {

SqlDialect::SqlDialect(const QString &driver) : m_dialect(driver) {}

bool SqlDialect::oracleLike() const {
    return m_dialect.oracleLike();
}

QString SqlDialect::dateSlot() const {
    return m_dialect.dateSlot();
}

QString SqlDialect::paged(const QString &sql, int offset, int count) const {
    return m_dialect.paged(sql, qMax(0, offset), qMax(0, count));
}

DbParam SqlDialect::dateParam(const QDateTime &time) {
    return db::SqlDialect::dateParam(time.toLocalTime());
}

QDateTime SqlDialect::timeOf(const DbValue &value, qint64 msec) {
    const QDateTime time = db::SqlDialect::dateOf(value);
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
