#ifndef ARP_DBMAINT_SQL_DIALECT_H
#define ARP_DBMAINT_SQL_DIALECT_H

/*
 * 备份、恢复按表目录拼语句。库的种类和标识符引号取 arp_db 的公共方言（arp/db/sql_dialect.h：一律双引号，
 * MySQL 的驱动会话开了 ANSI_QUOTES）；日期参数（Oracle、达梦用 TO_DATE 指定格式，不依赖会话的
 * NLS_DATE_FORMAT）、Oracle 会话的小数点在这里。
 * 表名和列名只来自表目录，不拼接用户输入。
 */

#include "arp/db/database.h"
#include "arp/dbmaint/table_catalog.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace arp {
namespace dbmaint {

enum class Dialect { Sqlite, Oracle, Dameng, Mysql };

Dialect dialectOf(const arp::db::Database &db);
QString quoteIdent(Dialect dialect, const QString &name);
QString quotedTable(Dialect dialect, const CatalogTable &table);

/* 参数占位：日期列在 Oracle、达梦上写成 TO_DATE(?, 'YYYY-MM-DD HH24:MI:SS')。 */
QString placeholder(Dialect dialect, const CatalogColumn &column);
/* 写库前的参数：日期文本按目标库规范化，其余原样。 */
DbParam paramFor(Dialect dialect, const CatalogColumn &column, const DbValue &value);

/* 读出来的日期统一成「YYYY-MM-DD HH:MM:SS」：Qt 的 Oracle、MySQL 驱动给出带 T 的写法。 */
void normalizeRow(const CatalogTable &table, const QVector<int> &columns, DbRow *row);

/* 「列 = ? AND 列 = ?」，列按 columns 给出的下标。 */
QString keyCondition(Dialect dialect, const CatalogTable &table, const QVector<int> &keyColumns);
QString selectSql(Dialect dialect, const CatalogTable &table, const QVector<int> &columns,
                  const QString &where, bool orderByKey);
QString insertSql(Dialect dialect, const CatalogTable &table, const QVector<int> &columns);
QString updateSql(Dialect dialect, const CatalogTable &table, const QVector<int> &setColumns,
                  const QVector<int> &keyColumns);
QString deleteSql(Dialect dialect, const CatalogTable &table, const QString &where);
QString countSql(Dialect dialect, const CatalogTable &table, const QString &where);

/* 写库前的会话设置：Oracle 把小数点设成 '.'，数值按文本绑定时不受地区设置影响。 */
bool prepareWriteSession(arp::db::Database *db, Dialect dialect, QString *errorMessage);

/* 全部列的下标 0..n-1。 */
QVector<int> allColumns(const CatalogTable &table);

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_SQL_DIALECT_H
