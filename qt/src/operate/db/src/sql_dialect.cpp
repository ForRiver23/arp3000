#include "arp/db/sql_dialect.h"

#include "arp/db/database.h"

#include <QStringList>

#include <cstddef>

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

bool isWordChar(QChar c) {
    return c.isLetterOrNumber() || c == QLatin1Char('_') || c == QLatin1Char('$')
           || c == QLatin1Char('#');
}

/* text 从 at 起是不是一个独立的关键字（大小写不敏感，前后不连着标识符字符）。 */
bool keywordAt(const QString &text, int at, const char *word) {
    const QLatin1String key(word);
    if (at < 0 || at + key.size() > text.size()) {
        return false;
    }
    if (text.midRef(at, key.size()).compare(key, Qt::CaseInsensitive) != 0) {
        return false;
    }
    const bool startOk = at == 0 || !isWordChar(text.at(at - 1));
    const int end = at + key.size();
    return startOk && (end >= text.size() || !isWordChar(text.at(end)));
}

/*
 * 顶层 SELECT 列表：跳过引号和括号里的内容，取第一个 SELECT（及 DISTINCT）之后、第一个顶层 FROM 之前的部分，
 * 按顶层逗号切开。语句不是以 SELECT 开头（如 WITH）、引号括号不配对时返回假。
 */
bool topLevelSelectItems(const QString &sql, QStringList *items) {
    const QString text = sql.trimmed();
    if (!keywordAt(text, 0, "SELECT")) {
        return false;
    }
    int start = 6;
    while (start < text.size() && text.at(start).isSpace()) {
        ++start;
    }
    if (keywordAt(text, start, "DISTINCT")) {
        start += 8;
    }
    int depth = 0;
    QChar quote;
    int itemStart = start;
    for (int i = start; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (!quote.isNull()) {
            if (c == quote) {
                quote = QChar();
            }
            continue;
        }
        if (c == QLatin1Char('\'') || c == QLatin1Char('"')) {
            quote = c;
        } else if (c == QLatin1Char('(')) {
            ++depth;
        } else if (c == QLatin1Char(')')) {
            if (--depth < 0) {
                return false;
            }
        } else if (depth == 0 && c == QLatin1Char(',')) {
            items->append(text.mid(itemStart, i - itemStart).trimmed());
            itemStart = i + 1;
        } else if (depth == 0 && keywordAt(text, i, "FROM")) {
            items->append(text.mid(itemStart, i - itemStart).trimmed());
            return true;
        }
    }
    return false;
}

/* 单独成列时不是列名的关键字：这些项没有可引用的输出名。 */
bool isReservedWord(const QString &word) {
    static const char *const kWords[] = {"NULL", "END", "TRUE", "FALSE", "SYSDATE", "ROWNUM",
                                         "LEVEL", "DISTINCT", "AS", "CASE", "ELSE", "THEN"};
    for (std::size_t i = 0; i < sizeof(kWords) / sizeof(kWords[0]); ++i) {
        if (word.compare(QLatin1String(kWords[i]), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

/*
 * 一个选择项在外层可以引用的输出名：末尾是引号标识符或普通标识符，并且它要么就是整项（列名、带表别名的
 * 列名），要么前面是 AS 或一个完整的操作数（列别名）。表达式没有别名、通配符、字面量等返回空串。
 */
QString outputNameOf(const QString &item) {
    if (item.isEmpty() || item.endsWith(QLatin1Char('*'))) {
        return QString();
    }
    int nameStart = -1;
    if (item.endsWith(QLatin1Char('"'))) {
        nameStart = item.lastIndexOf(QLatin1Char('"'), item.size() - 2);
        if (nameStart < 0) {
            return QString();
        }
    } else {
        int i = item.size();
        while (i > 0 && isWordChar(item.at(i - 1))) {
            --i;
        }
        if (i == item.size() || item.at(i).isDigit()) {
            return QString();
        }
        nameStart = i;
    }
    const QString name = item.mid(nameStart);
    if (!name.startsWith(QLatin1Char('"')) && isReservedWord(name)) {
        return QString();
    }
    const QString before = item.left(nameStart);
    const QString head = before.trimmed();
    if (head.isEmpty()) {
        return name;
    }
    if (before.endsWith(QLatin1Char('.'))) {
        /* 带表别名的列名：前面只能是一个标识符。 */
        const QString qualifier = before.left(before.size() - 1);
        for (int i = 0; i < qualifier.size(); ++i) {
            if (!isWordChar(qualifier.at(i)) && qualifier.at(i) != QLatin1Char('"')) {
                return QString();
            }
        }
        return qualifier.isEmpty() ? QString() : name;
    }
    if (!before.at(before.size() - 1).isSpace()) {
        return QString();
    }
    if (head.size() >= 2 && keywordAt(head, head.size() - 2, "AS")) {
        return head.size() > 2 ? name : QString();
    }
    const QChar last = head.at(head.size() - 1);
    if (isWordChar(last) || last == QLatin1Char(')') || last == QLatin1Char('\'')
        || last == QLatin1Char('"')) {
        return name;
    }
    return QString();
}

/* 顺序与顶层选择项一致的外层列表；有一项给不出输出名或输出名重复时返回空串。 */
QString outerColumnList(const QString &sql) {
    QStringList items;
    if (!topLevelSelectItems(sql, &items) || items.isEmpty()) {
        return QString();
    }
    QStringList names;
    QStringList seen;
    for (int i = 0; i < items.size(); ++i) {
        const QString name = outputNameOf(items.at(i));
        if (name.isEmpty()) {
            return QString();
        }
        const QString key = name.startsWith(QLatin1Char('"')) ? name : name.toUpper();
        const QString bare = name.startsWith(QLatin1Char('"')) ? name.mid(1, name.size() - 2) : key;
        if (seen.contains(bare) || bare.compare(QLatin1String("PAGED_RN"), Qt::CaseInsensitive) == 0) {
            return QString();
        }
        seen << bare;
        names << name;
    }
    return names.join(QStringLiteral(", "));
}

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
    const qint64 skip = offset < 0 ? 0 : offset;
    const qint64 take = count < 0 ? 0 : count;
    if (oracleLike()) {
        if (skip == 0) {
            /* 从第一条取：一层 ROWNUM 就够，结果列与原查询完全一致。 */
            return QStringLiteral("SELECT * FROM (%1) WHERE ROWNUM <= %2").arg(sql).arg(take);
        }
        /*
         * 中间的页要套两层，里层多出行号列 PAGED_RN。能从顶层选择项得出全部输出名时，外层按名字列出
         * 原来的列，结果不带 PAGED_RN；得不出时（通配符、无别名的表达式）退回 SELECT *，行末多一列行号，
         * 按下标读前几列的调用方不受影响。
         */
        const QString columns = outerColumnList(sql);
        return QStringLiteral("SELECT %1 FROM (SELECT PAGED_Q.*, ROWNUM PAGED_RN FROM (%2) PAGED_Q "
                              "WHERE ROWNUM <= %3) WHERE PAGED_RN > %4")
            .arg(columns.isEmpty() ? QStringLiteral("*") : columns, sql)
            .arg(skip + take)
            .arg(skip);
    }
    return QStringLiteral("%1 LIMIT %2 OFFSET %3").arg(sql).arg(take).arg(skip);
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
