#include "arp/db/sql_dialect.h"

#include "arp/db/database.h"

#include <QStringList>

namespace arp {
namespace db {

namespace {

SqlDialect::Kind kindOf(const QString &driver) {
    const QString name = driver.trimmed().toLower();
    if (name == QLatin1String("sqlite")) {
        return SqlDialect::Kind::Sqlite;
    }
    if (name == QLatin1String("oracle")) {
        return SqlDialect::Kind::Oracle;
    }
    if (name == QLatin1String("dameng")) {
        return SqlDialect::Kind::Dameng;
    }
    if (name == QLatin1String("mysql")) {
        return SqlDialect::Kind::MySql;
    }
    return SqlDialect::Kind::Unknown;
}

const char kDateTimeFormat[] = "yyyy-MM-dd HH:mm:ss";
const char kDayFormat[] = "yyyy-MM-dd";

} // namespace

SqlDialect::SqlDialect(const QString &driver)
    : m_kind(kindOf(driver))
{
}

SqlDialect::Kind SqlDialect::kind() const {
    return m_kind;
}

bool SqlDialect::oracleLike() const {
    return m_kind == Kind::Oracle || m_kind == Kind::Dameng;
}

QString SqlDialect::quote(const QString &identifier) {
    QString escaped = identifier;
    escaped.replace(QLatin1Char('"'), QLatin1String("\"\""));
    return QLatin1Char('"') + escaped + QLatin1Char('"');
}

QString SqlDialect::dateSlot() const {
    return oracleLike() ? QStringLiteral("TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')") : QStringLiteral("?");
}

QString SqlDialect::daySlot() const {
    return oracleLike() ? QStringLiteral("TO_DATE(?, 'YYYY-MM-DD')") : QStringLiteral("?");
}

QString SqlDialect::dateText(const QString &column) const {
    return oracleLike() ? QStringLiteral("TO_CHAR(%1, 'YYYY-MM-DD HH24:MI:SS')").arg(column) : column;
}

QString SqlDialect::paged(const QString &sql, int offset, int count) const {
    if (oracleLike()) {
        return QStringLiteral("SELECT * FROM (SELECT PAGED_Q.*, ROWNUM PAGED_RN FROM (%1) PAGED_Q "
                              "WHERE ROWNUM <= %2) WHERE PAGED_RN > %3")
            .arg(sql)
            .arg(offset + count)
            .arg(offset);
    }
    return QStringLiteral("%1 LIMIT %2 OFFSET %3").arg(sql).arg(count).arg(offset);
}

int SqlDialect::inListLimit() const {
    return 500;
}

DbParam SqlDialect::dateParam(const QDateTime &time) {
    return time.isValid() ? DbParam::text(time.toString(QLatin1String(kDateTimeFormat)))
                          : DbParam::nullParam();
}

DbParam SqlDialect::dayParam(const QDate &day) {
    return day.isValid() ? DbParam::text(day.toString(QLatin1String(kDayFormat)))
                         : DbParam::nullParam();
}

QDateTime SqlDialect::dateOf(const DbValue &value) {
    return value.isNull() ? QDateTime() : dateOf(value.text());
}

QDateTime SqlDialect::dateOf(const QString &text) {
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return QDateTime();
    }
    QDateTime when = QDateTime::fromString(trimmed, QLatin1String(kDateTimeFormat));
    if (!when.isValid()) {
        when = QDateTime::fromString(trimmed, Qt::ISODateWithMs);
    }
    if (!when.isValid()) {
        when = QDateTime::fromString(trimmed, QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    }
    if (!when.isValid()) {
        const QDate day = QDate::fromString(trimmed, QLatin1String(kDayFormat));
        if (day.isValid()) {
            when = QDateTime(day, QTime(0, 0));
        }
    }
    if (when.isValid() && when.timeSpec() != Qt::LocalTime) {
        /* 带时区后缀的 ISO 写法：库里的 DATE 没有时区，统一按本机时间解释同一个钟面时间。 */
        when = QDateTime(when.date(), when.time(), Qt::LocalTime);
    }
    return when;
}

} // namespace db
} // namespace arp
