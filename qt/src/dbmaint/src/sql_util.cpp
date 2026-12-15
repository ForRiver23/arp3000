#include "sql_util.h"

#include "schema.h"
#include "maint_text.h"

#include "arp/db/sql_dialect.h"

#include <QDateTime>

namespace arp {
namespace dbmaint {

namespace {

bool setError(QString *errorMessage, const QString &text)
{
    if (errorMessage != 0) {
        *errorMessage = text;
    }
    return false;
}

QString sqlText(const QString &text)
{
    QString escaped = text;
    escaped.replace(QLatin1Char('\''), QLatin1String("''"));
    return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

} // namespace

bool isIntegerText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return false;
    }
    int end = trimmed.size();
    const int dot = trimmed.indexOf(QLatin1Char('.'));
    if (dot > 0 && dot + 1 < trimmed.size()) {
        for (int i = dot + 1; i < trimmed.size(); ++i) {
            if (trimmed.at(i) != QLatin1Char('0')) {
                return false;
            }
        }
        end = dot;
    }
    for (int i = 0; i < end; ++i) {
        const ushort ch = trimmed.at(i).unicode();
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    return end > 0;
}

bool isNumberText(const QString &text)
{
    if (text.isEmpty()) {
        return false;
    }
    int index = 0;
    if (text.at(0) == QLatin1Char('-')) {
        if (text.size() == 1) {
            return false;
        }
        index = 1;
    }
    bool dot = false;
    bool digit = false;
    for (; index < text.size(); ++index) {
        const QChar ch = text.at(index);
        if (ch.isDigit()) {
            digit = true;
            continue;
        }
        if (ch == QLatin1Char('.') && !dot) {
            dot = true;
            continue;
        }
        return false;
    }
    return digit;
}

bool normalizeDateTime(const QString &text, QString *normalized, QString *errorMessage)
{
    const QString trimmed = text.trimmed();
    QDateTime dateTime = arp::db::SqlDialect::dateOf(trimmed);
    if (!dateTime.isValid()) {
        const QDate date = QDate::fromString(trimmed, QString::fromLatin1("yyyy-MM-dd"));
        if (!date.isValid()) {
            return setError(errorMessage, trLine("时间格式应为年-月-日或年-月-日 时:分:秒"));
        }
        dateTime = QDateTime(date, QTime(0, 0));
    }
    if (normalized != 0) {
        *normalized = dateTime.toString(QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    }
    return true;
}

QString quoteIdent(const QString &name)
{
    const QString key = name.trimmed().toUpper();
    if (!isSafeIdent(key)) {
        return QString();
    }
    return QLatin1Char('"') + key + QLatin1Char('"');
}

QString cutoffIso(int years, const QDate &today)
{
    if (years < 0 || !today.isValid()) {
        return QString();
    }
    const QDate day = today.addYears(-years);
    return day.toString(QString::fromLatin1("yyyy-MM-dd")) + QString::fromLatin1(" 00:00:00");
}

SqlDialect sessionDialectOf(const QString &driver)
{
    switch (arp::db::SqlDialect(driver).kind()) {
        case arp::db::SqlDialect::Kind::Sqlite:
            return SqlDialectSqlite;
        case arp::db::SqlDialect::Kind::MySql:
            return SqlDialectMysql;
        default:
            return SqlDialectOracle;
    }
}

/*
 * Oracle、达梦用 TO_DATE；SQLite 里日期存的是 YYYY-MM-DD HH24:MI:SS 文本，MySQL 的 DATETIME 也收这个写法，
 * 都直接写字符串字面量。以前只分 SQLite 和其余，MySQL 上也写了 TO_DATE，语句报错。
 */
QString dateLiteral(const QString &normalized, SqlDialect dialect)
{
    if (dialect == SqlDialectSqlite || dialect == SqlDialectMysql) {
        return QLatin1Char('\'') + normalized + QLatin1Char('\'');
    }
    return QString::fromLatin1("TO_DATE('") + normalized + QString::fromLatin1("','YYYY-MM-DD HH24:MI:SS')");
}

QString olderThanClause(const QString &column, const QString &cutoff, SqlDialect dialect)
{
    const QString quoted = quoteIdent(column);
    if (quoted.isEmpty() || cutoff.isEmpty()) {
        return QString();
    }
    return quoted + QString::fromLatin1(" < ") + dateLiteral(cutoff, dialect);
}

QString countStatement(const QString &table, const QString &whereClause)
{
    const QString quoted = quoteIdent(table);
    if (quoted.isEmpty()) {
        return QString();
    }
    QString sql = QString::fromLatin1("SELECT COUNT(*) FROM ") + quoted;
    if (!whereClause.isEmpty()) {
        sql += QString::fromLatin1(" WHERE ") + whereClause;
    }
    return sql;
}

QString deleteStatement(const QString &table, const QString &whereClause)
{
    const QString quoted = quoteIdent(table);
    if (quoted.isEmpty() || whereClause.isEmpty()) {
        return QString();
    }
    return QString::fromLatin1("DELETE FROM ") + quoted + QString::fromLatin1(" WHERE ") + whereClause;
}

QString selectStatement(const QString &table, const QStringList &columns, const QString &whereClause)
{
    const QString quotedTable = quoteIdent(table);
    if (quotedTable.isEmpty() || columns.isEmpty()) {
        return QString();
    }
    QStringList quotedColumns;
    for (int i = 0; i < columns.size(); ++i) {
        const QString quoted = quoteIdent(columns.at(i));
        if (quoted.isEmpty()) {
            return QString();
        }
        quotedColumns.append(quoted);
    }
    QString sql = QString::fromLatin1("SELECT ") + quotedColumns.join(QString::fromLatin1(", "))
        + QString::fromLatin1(" FROM ") + quotedTable;
    if (!whereClause.isEmpty()) {
        sql += QString::fromLatin1(" WHERE ") + whereClause;
    }
    return sql;
}

bool checkValue(const SqlValue &value, int kind, QString *errorMessage)
{
    QString literal;
    return sqlLiteral(value, kind, SqlDialectOracle, &literal, errorMessage);
}

bool sqlLiteral(const SqlValue &value, int kind, SqlDialect dialect, QString *literal, QString *errorMessage)
{
    if (literal == 0) {
        return setError(errorMessage, trLine("语句输出为空"));
    }
    if (value.isNull || value.text.isEmpty()) {
        *literal = QString::fromLatin1("NULL");
        return true;
    }
    if (kind == ColumnNumber) {
        if (!isNumberText(value.text)) {
            return setError(errorMessage, trLine("数字列里有不能识别的内容"));
        }
        *literal = value.text;
        return true;
    }
    if (kind == ColumnDate) {
        QString normalized;
        if (!normalizeDateTime(value.text, &normalized, errorMessage)) {
            return false;
        }
        *literal = dateLiteral(normalized, dialect);
        return true;
    }
    *literal = sqlText(value.text);
    return true;
}

bool updateStatement(const QString &table,
                     const QStringList &columns,
                     const QVector<int> &kinds,
                     const QVector<SqlValue> &values,
                     SqlDialect dialect,
                     const QString &whereClause,
                     QString *sql,
                     QString *errorMessage)
{
    if (whereClause.isEmpty()) {
        return setError(errorMessage, trLine("拒绝不带条件的更新"));
    }
    if (columns.size() != kinds.size() || columns.size() != values.size() || columns.isEmpty()) {
        return setError(errorMessage, trLine("写入列和值的数量不一致"));
    }
    const QString quotedTable = quoteIdent(table);
    if (quotedTable.isEmpty()) {
        return setError(errorMessage, trLine("表名不能用于语句"));
    }
    QStringList assigns;
    for (int i = 0; i < columns.size(); ++i) {
        const QString quoted = quoteIdent(columns.at(i));
        if (quoted.isEmpty()) {
            return setError(errorMessage, trLine("列名不能用于语句"));
        }
        QString literal;
        if (!sqlLiteral(values.at(i), kinds.at(i), dialect, &literal, errorMessage)) {
            return false;
        }
        assigns.append(quoted + QString::fromLatin1(" = ") + literal);
    }
    if (sql != 0) {
        *sql = QString::fromLatin1("UPDATE ") + quotedTable + QString::fromLatin1(" SET ")
            + assigns.join(QString::fromLatin1(", ")) + QString::fromLatin1(" WHERE ") + whereClause;
    }
    return true;
}

} // namespace dbmaint
} // namespace arp
