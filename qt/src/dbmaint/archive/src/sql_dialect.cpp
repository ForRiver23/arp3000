#include "sql_dialect.h"

namespace arp {
namespace dbmaint {

namespace {

/* 「2026-11-09T09:30:00」「2026-11-09T09:30:00.000Z」之类转成「2026-11-09 09:30:00」。 */
QString canonicalDate(const QString &text) {
    if (text.size() >= 19 && text.at(10) == QLatin1Char('T')) {
        QString out = text.left(19);
        out[10] = QLatin1Char(' ');
        return out;
    }
    return text;
}

}  // namespace

Dialect dialectOf(const arp::db::Database &db) {
    switch (db.dialect().kind()) {
        case arp::db::SqlDialect::Kind::Oracle:
            return Dialect::Oracle;
        case arp::db::SqlDialect::Kind::Dameng:
            return Dialect::Dameng;
        case arp::db::SqlDialect::Kind::MySql:
            return Dialect::Mysql;
        default:
            return Dialect::Sqlite;
    }
}

/* 标识符一律双引号，四种库都认（MySQL 的驱动会话开了 ANSI_QUOTES，arp/db/sql_dialect.h）。 */
QString quoteIdent(Dialect, const QString &name) { return arp::db::SqlDialect::quote(name); }

QString quotedTable(Dialect dialect, const CatalogTable &table) {
    return quoteIdent(dialect, tableName(table));
}

QString placeholder(Dialect dialect, const CatalogColumn &column) {
    if (column.type != ColumnTypeDate) {
        return QStringLiteral("?");
    }
    /* 日期参数的写法取公共方言（Oracle、达梦是 TO_DATE 指定格式，其余直接收文本）。 */
    const char *driver = dialect == Dialect::Oracle   ? "oracle"
                         : dialect == Dialect::Dameng ? "dameng"
                         : dialect == Dialect::Mysql  ? "mysql"
                                                      : "sqlite";
    return arp::db::SqlDialect(QLatin1String(driver)).dateSlot();
}

DbParam paramFor(Dialect dialect, const CatalogColumn &column, const DbValue &value) {
    if (value.isNull()) {
        return DbParam::nullParam();
    }
    if (value.isBytes()) {
        return DbParam::bytes(value.data);
    }
    if (value.isInteger()) {
        return DbParam::integerParam(value.integer);
    }
    if (value.isReal()) {
        return DbParam::realParam(value.real);
    }
    if (column.type == ColumnTypeDate && dialect != Dialect::Sqlite) {
        /* Oracle、达梦按格式串解析，MySQL 收这个写法；毫秒和时区后缀去掉（DATE 不带）。 */
        QString text = canonicalDate(value.text());
        if (text.size() > 19 && text.at(10) == QLatin1Char(' ')) {
            text = text.left(19);
        }
        return DbParam::text(text);
    }
    return DbParam::text(value.text());
}

void normalizeRow(const CatalogTable &table, const QVector<int> &columns, DbRow *row) {
    for (int i = 0; i < columns.size() && i < row->size(); ++i) {
        DbValue &value = (*row)[i];
        if (table.columns[columns.at(i)].type == ColumnTypeDate && value.isText()) {
            const QString text = value.text();
            const QString canonical = canonicalDate(text);
            if (canonical != text) {
                value = DbValue::textValue(canonical);
            }
        }
    }
}

QString keyCondition(Dialect dialect, const CatalogTable &table, const QVector<int> &keyColumns) {
    QStringList parts;
    for (int i = 0; i < keyColumns.size(); ++i) {
        const CatalogColumn &column = table.columns[keyColumns.at(i)];
        parts.append(quoteIdent(dialect, QString::fromUtf8(column.name)) + QStringLiteral(" = ") +
                     placeholder(dialect, column));
    }
    return parts.join(QStringLiteral(" AND "));
}

QString selectSql(Dialect dialect, const CatalogTable &table, const QVector<int> &columns,
                  const QString &where, bool orderByKey) {
    QStringList names;
    for (int i = 0; i < columns.size(); ++i) {
        names.append(quoteIdent(dialect, QString::fromUtf8(table.columns[columns.at(i)].name)));
    }
    QString sql = QStringLiteral("SELECT %1 FROM %2").arg(names.join(QStringLiteral(", ")),
                                                          quotedTable(dialect, table));
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where;
    }
    const QVector<int> key = primaryKeyIndexes(table);
    if (orderByKey && !key.isEmpty()) {
        QStringList order;
        for (int i = 0; i < key.size(); ++i) {
            order.append(quoteIdent(dialect, QString::fromUtf8(table.columns[key.at(i)].name)));
        }
        sql += QStringLiteral(" ORDER BY ") + order.join(QStringLiteral(", "));
    }
    return sql;
}

QString insertSql(Dialect dialect, const CatalogTable &table, const QVector<int> &columns) {
    QStringList names;
    QStringList marks;
    for (int i = 0; i < columns.size(); ++i) {
        const CatalogColumn &column = table.columns[columns.at(i)];
        names.append(quoteIdent(dialect, QString::fromUtf8(column.name)));
        marks.append(placeholder(dialect, column));
    }
    return QStringLiteral("INSERT INTO %1 (%2) VALUES (%3)")
        .arg(quotedTable(dialect, table), names.join(QStringLiteral(", ")), marks.join(QStringLiteral(", ")));
}

QString updateSql(Dialect dialect, const CatalogTable &table, const QVector<int> &setColumns,
                  const QVector<int> &keyColumns) {
    QStringList sets;
    for (int i = 0; i < setColumns.size(); ++i) {
        const CatalogColumn &column = table.columns[setColumns.at(i)];
        sets.append(quoteIdent(dialect, QString::fromUtf8(column.name)) + QStringLiteral(" = ") +
                    placeholder(dialect, column));
    }
    return QStringLiteral("UPDATE %1 SET %2 WHERE %3")
        .arg(quotedTable(dialect, table), sets.join(QStringLiteral(", ")),
             keyCondition(dialect, table, keyColumns));
}

QString deleteSql(Dialect dialect, const CatalogTable &table, const QString &where) {
    QString sql = QStringLiteral("DELETE FROM %1").arg(quotedTable(dialect, table));
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where;
    }
    return sql;
}

QString countSql(Dialect dialect, const CatalogTable &table, const QString &where) {
    QString sql = QStringLiteral("SELECT COUNT(*) FROM %1").arg(quotedTable(dialect, table));
    if (!where.isEmpty()) {
        sql += QStringLiteral(" WHERE ") + where;
    }
    return sql;
}

bool prepareWriteSession(arp::db::Database *db, Dialect dialect, QString *errorMessage) {
    if (dialect != Dialect::Oracle) {
        return true;
    }
    return db->exec(QStringLiteral("ALTER SESSION SET NLS_NUMERIC_CHARACTERS = '.,'"), errorMessage);
}

QVector<int> allColumns(const CatalogTable &table) {
    QVector<int> columns;
    for (int i = 0; i < table.columnCount; ++i) {
        columns.append(i);
    }
    return columns;
}

}  // namespace dbmaint
}  // namespace arp
