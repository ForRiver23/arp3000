#include "mapping_validator.h"
#include "import_table_schema.h"
#include "import_translate.h"

#include <QHash>
#include <QMap>

namespace arp {
namespace import {

MappingValidationResult MappingValidator::validate(const ImportDocument &document, const ColumnMapper &mapper)
{
    MappingValidationResult result;
    result.ok = true;

    const QList<ImportRow> rows = document.rows();
    if (rows.isEmpty()) {
        result.ok = false;
        result.errors << importTr("没有可导入的数据行");
        return result;
    }

    const QStringList sources = mapper.sourceColumns();
    if (sources.isEmpty()) {
        result.warnings << importTr("未配置列映射，将按源列名直接匹配");
    }

    for (int i = 0; i < rows.size(); ++i) {
        const ImportRow &row = rows.at(i);
        const QString pk = row.primaryKeyValue();
        if (pk.isEmpty()) {
            result.ok = false;
            result.errors << importTr("第 %1 行缺少主键").arg(i + 1);
        }
        const QString table = QLatin1String(tableName(row.targetTable()));
        if (!isAllowedTableName(table)) {
            result.ok = false;
            result.errors << importTr("第 %1 行目标表不在白名单").arg(i + 1);
        }
    }

    /* 不在目标表里、却有值的列：按表汇总一句提示，这些列不导入。 */
    QMap<int, QStringList> dropped;
    for (int i = 0; i < rows.size(); ++i) {
        const QStringList columns = droppedColumns(rows.at(i));
        QStringList &list = dropped[static_cast<int>(rows.at(i).targetTable())];
        for (int c = 0; c < columns.size(); ++c) {
            if (!list.contains(columns.at(c))) {
                list.append(columns.at(c));
            }
        }
    }
    for (QMap<int, QStringList>::const_iterator it = dropped.constBegin(); it != dropped.constEnd(); ++it) {
        if (!it.value().isEmpty()) {
            result.warnings << importTr("%1：%2 这些列不导入")
                                   .arg(tableTitle(static_cast<AllowedTable>(it.key())),
                                        it.value().join(importTr("、")));
        }
    }

    QHash<QString, int> seenKeys;
    for (int i = 0; i < rows.size(); ++i) {
        const ImportRow &row = rows.at(i);
        const QString key = QLatin1String(tableName(row.targetTable())) + QLatin1Char(':') + row.primaryKeyValue();
        if (seenKeys.contains(key)) {
            result.warnings << importTr("主键 %1 重复出现，将按更新处理").arg(key);
        }
        seenKeys.insert(key, i);
    }

    return result;
}

} // namespace import
} // namespace arp
