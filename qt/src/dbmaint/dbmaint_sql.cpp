#include "dbmaint_sql.h"

#include "dbmaint_schema.h"
#include "dbmaint_text.h"

#include <QDateTime>
#include <QFile>
#include <QTextStream>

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
    if (text.isEmpty()) {
        return false;
    }
    for (int i = 0; i < text.size(); ++i) {
        const ushort ch = text.at(i).unicode();
        if (ch < '0' || ch > '9') {
            return false;
        }
    }
    return true;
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
    QDateTime dateTime = QDateTime::fromString(trimmed, QString::fromLatin1("yyyy-MM-dd HH:mm:ss"));
    if (!dateTime.isValid()) {
        const QDate date = QDate::fromString(trimmed, QString::fromLatin1("yyyy-MM-dd"));
        if (!date.isValid()) {
            return setError(errorMessage, trLine("时间格式应为年-月-日或年-月-日 时:分:秒"));
        }
        dateTime = date.startOfDay();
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

/* Oracle 用 TO_DATE；SQLite 里日期存的是 YYYY-MM-DD HH24:MI:SS 文本，直接写字符串字面量。 */
QString dateLiteral(const QString &normalized, SqlDialect dialect)
{
    if (dialect == SqlDialectSqlite) {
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

bool insertStatement(const QString &table,
                     const QStringList &columns,
                     const QVector<int> &kinds,
                     const QVector<SqlValue> &values,
                     SqlDialect dialect,
                     QString *sql,
                     QString *errorMessage)
{
    if (columns.size() != kinds.size() || columns.size() != values.size() || columns.isEmpty()) {
        return setError(errorMessage, trLine("写入列和值的数量不一致"));
    }
    const QString quotedTable = quoteIdent(table);
    if (quotedTable.isEmpty()) {
        return setError(errorMessage, trLine("表名不能用于语句"));
    }
    QStringList quotedColumns;
    QStringList literals;
    for (int i = 0; i < columns.size(); ++i) {
        const QString quoted = quoteIdent(columns.at(i));
        if (quoted.isEmpty()) {
            return setError(errorMessage, trLine("列名不能用于语句"));
        }
        QString literal;
        if (!sqlLiteral(values.at(i), kinds.at(i), dialect, &literal, errorMessage)) {
            return false;
        }
        quotedColumns.append(quoted);
        literals.append(literal);
    }
    if (sql != 0) {
        *sql = QString::fromLatin1("INSERT INTO ") + quotedTable + QString::fromLatin1(" (")
            + quotedColumns.join(QString::fromLatin1(", ")) + QString::fromLatin1(") VALUES (")
            + literals.join(QString::fromLatin1(", ")) + QLatin1Char(')');
    }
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

bool readTextFile(const QString &path, QString *text, QString *errorMessage)
{
    if (path.trimmed().isEmpty()) {
        return setError(errorMessage, trLine("还没有选择文件"));
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return setError(errorMessage, trLine("无法读取文件"));
    }
    const qint64 limit = 8 * 1024 * 1024;
    if (file.size() > limit) {
        return setError(errorMessage, trLine("文件超过 8MB，请拆开后再导入"));
    }
    const QByteArray bytes = file.readAll();
    if (text != 0) {
        *text = QString::fromUtf8(bytes);
    }
    return true;
}

bool parseCsv(const QString &text,
              QStringList *headers,
              QVector<QVector<SqlValue> > *rows,
              QString *errorMessage)
{
    QString body = text;
    if (!body.isEmpty() && body.at(0) == QChar(0xFEFF)) {
        body = body.mid(1);
    }
    QVector<QStringList> records;
    QStringList current;
    QString field;
    bool inQuotes = false;
    for (int i = 0; i < body.size(); ++i) {
        const QChar ch = body.at(i);
        if (inQuotes) {
            if (ch == QLatin1Char('"')) {
                if (i + 1 < body.size() && body.at(i + 1) == QLatin1Char('"')) {
                    field += QLatin1Char('"');
                    ++i;
                } else {
                    inQuotes = false;
                }
            } else {
                field += ch;
            }
            continue;
        }
        if (ch == QLatin1Char('"')) {
            inQuotes = true;
            continue;
        }
        if (ch == QLatin1Char(',')) {
            current.append(field);
            field.clear();
            continue;
        }
        if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
            if (ch == QLatin1Char('\r') && i + 1 < body.size() && body.at(i + 1) == QLatin1Char('\n')) {
                ++i;
            }
            current.append(field);
            field.clear();
            bool blank = true;
            for (int c = 0; c < current.size(); ++c) {
                if (!current.at(c).trimmed().isEmpty()) {
                    blank = false;
                    break;
                }
            }
            if (!blank) {
                records.append(current);
            }
            current.clear();
            continue;
        }
        field += ch;
    }
    if (inQuotes) {
        return setError(errorMessage, trLine("文件里的引号没有闭合"));
    }
    if (!field.isEmpty() || !current.isEmpty()) {
        current.append(field);
        bool blank = true;
        for (int c = 0; c < current.size(); ++c) {
            if (!current.at(c).trimmed().isEmpty()) {
                blank = false;
                break;
            }
        }
        if (!blank) {
            records.append(current);
        }
    }
    if (records.isEmpty()) {
        return setError(errorMessage, trLine("文件是空的"));
    }
    QStringList headerRow = records.at(0);
    QStringList parsedHeaders;
    for (int i = 0; i < headerRow.size(); ++i) {
        const QString name = headerRow.at(i).trimmed().toUpper();
        if (!isSafeIdent(name)) {
            return setError(errorMessage, trLine("文件首行有不能识别的列名"));
        }
        if (parsedHeaders.contains(name)) {
            return setError(errorMessage, trLine("文件首行有重复列"));
        }
        parsedHeaders.append(name);
    }
    QVector<QVector<SqlValue> > parsedRows;
    for (int r = 1; r < records.size(); ++r) {
        const QStringList record = records.at(r);
        if (record.size() != parsedHeaders.size()) {
            return setError(errorMessage, trLine("有一行的列数和首行不一致"));
        }
        QVector<SqlValue> values;
        for (int c = 0; c < record.size(); ++c) {
            const QString cell = record.at(c).trimmed();
            if (cell.isEmpty()) {
                values.append(SqlValue::null());
            } else {
                values.append(SqlValue::fromText(cell));
            }
        }
        parsedRows.append(values);
    }
    if (parsedRows.isEmpty()) {
        return setError(errorMessage, trLine("文件里没有数据行"));
    }
    if (headers != 0) {
        *headers = parsedHeaders;
    }
    if (rows != 0) {
        *rows = parsedRows;
    }
    return true;
}

bool writeCsv(const QString &path,
              const QStringList &headers,
              const QVector<QVector<SqlValue> > &rows,
              QString *errorMessage)
{
    if (path.trimmed().isEmpty()) {
        return setError(errorMessage, trLine("还没有选择文件"));
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return setError(errorMessage, trLine("无法写入文件"));
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    for (int c = 0; c < headers.size(); ++c) {
        if (c > 0) {
            out << QLatin1Char(',');
        }
        out << headers.at(c);
    }
    out << QLatin1Char('\n');
    for (int r = 0; r < rows.size(); ++r) {
        const QVector<SqlValue> row = rows.at(r);
        if (row.size() != headers.size()) {
            return setError(errorMessage, trLine("导出行和列数不一致"));
        }
        for (int c = 0; c < row.size(); ++c) {
            if (c > 0) {
                out << QLatin1Char(',');
            }
            if (row.at(c).isNull) {
                continue;
            }
            const QString text = row.at(c).text;
            const bool quote = text.contains(QLatin1Char(',')) || text.contains(QLatin1Char('"'))
                || text.contains(QLatin1Char('\n')) || text.contains(QLatin1Char('\r'));
            if (!quote) {
                out << text;
                continue;
            }
            QString escaped = text;
            escaped.replace(QLatin1Char('"'), QLatin1String("\"\""));
            out << QLatin1Char('"') << escaped << QLatin1Char('"');
        }
        out << QLatin1Char('\n');
    }
    out.flush();
    if (out.status() != QTextStream::Ok) {
        return setError(errorMessage, trLine("写入文件时中断"));
    }
    return true;
}

} // namespace dbmaint
} // namespace arp
