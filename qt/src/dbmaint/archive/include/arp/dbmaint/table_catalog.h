#ifndef ARP_DBMAINT_TABLE_CATALOG_H
#define ARP_DBMAINT_TABLE_CATALOG_H

#include "arp/dbmaint/archive_export.h"

/*
 * 表目录：139 张业务表的列名、列序、类型、长度、可空、有没有缺省值和主键，以及「配置」「历史与日志」
 * 分组。
 * 由 db/ghlxagc-scada/tools/build_catalog.py 从 oracle_structure.sql 生成（src/table_catalog.inc），
 * 备份、恢复、导入、导出都按它工作，不新建表、不新建列。
 */

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

/* 列的类型。Text 是 VARCHAR2/CHAR，长度按 UTF-8 字节计；NText 是 NVARCHAR2，长度按字符计。 */
enum ColumnType {
    ColumnTypeNumber,
    ColumnTypeFloat,
    ColumnTypeText,
    ColumnTypeNText,
    ColumnTypeDate,
    ColumnTypeBlob
};

enum TableGroup {
    TableGroupConfig,
    TableGroupHistory
};

/* size 只对文本列有意义，precision/scale 只对 NUMBER(p,s)，没有的是 -1。
 * hasDefault：建表语句给了缺省值（ALTER TABLE … MODIFY … DEFAULT），插入时可以不给这一列。
 * 它不进结构版本：备份文件按列存数据，与缺省值无关。 */
struct CatalogColumn {
    const char *name;
    ColumnType type;
    int size;
    int precision;
    int scale;
    bool notNull;
    bool hasDefault;
};

/* primaryKey 是逗号分隔的主键列名，没有主键时是空串。 */
struct CatalogTable {
    const char *name;
    TableGroup group;
    const CatalogColumn *columns;
    int columnCount;
    const char *primaryKey;
};

/* 全部表，按 oracle_structure.sql 里的顺序。 */
ARP_DBMAINT_ARCHIVE_EXPORT const CatalogTable *catalogTables(int *count);
/* 按表名找（区分大小写，与库里一致），找不到返回空指针。 */
ARP_DBMAINT_ARCHIVE_EXPORT const CatalogTable *findCatalogTable(const QString &name);
/* 结构版本：表目录规范文本的 SHA-256（十六进制）。 */
ARP_DBMAINT_ARCHIVE_EXPORT QString catalogSchemaVersion();

ARP_DBMAINT_ARCHIVE_EXPORT QString tableName(const CatalogTable &table);
ARP_DBMAINT_ARCHIVE_EXPORT QStringList columnNames(const CatalogTable &table);
/* 主键列在 columns 里的下标，按主键顺序；没有主键时为空。 */
ARP_DBMAINT_ARCHIVE_EXPORT QVector<int> primaryKeyIndexes(const CatalogTable &table);
ARP_DBMAINT_ARCHIVE_EXPORT int columnIndex(const CatalogTable &table, const QString &column);

}  // namespace dbmaint
}  // namespace arp

#endif  // ARP_DBMAINT_TABLE_CATALOG_H
