#ifndef ARP_IMPORT_TABLE_SCHEMA_H
#define ARP_IMPORT_TABLE_SCHEMA_H

#include "import_allowed_tables.h"
#include "import_row.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

namespace arp {
namespace import {

/* 目标表的一列，来自数据库维护的表目录（由 oracle_structure.sql 生成）。
 * required：不可空又没有缺省值，导入的行必须给值。numeric：NUMBER 或 FLOAT 列，值要是数。 */
struct TargetColumn {
    QString name;
    bool required;
    bool numeric;
};

/* 目标表在结构文件里的全部列，按建表顺序。表不在目录里时为空。 */
QVector<TargetColumn> targetColumns(AllowedTable table);
bool isTargetColumn(AllowedTable table, const QString &column);
/* 目标表的业务名（遥测、遥信……），给校验结论用。 */
QString tableTitle(AllowedTable table);

/* 空格子：没有值、NULL 或只有空白。 */
bool isBlankValue(const QVariant &value);

/* 一行里真正写进目标表的部分：只留目标表有的列，空格子不写（插入时用表的缺省值，更新时保留原值）。 */
ImportRow targetPart(const ImportRow &row);
/* 一行里不在目标表、却有值的列（这些列不导入）。SIGNAL_TYPE 只用来分表，不算在内。 */
QStringList droppedColumns(const ImportRow &row);

} // namespace import
} // namespace arp

#endif // ARP_IMPORT_TABLE_SCHEMA_H
