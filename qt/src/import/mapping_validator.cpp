#include "mapping_validator.h"
#include "import_table_schema.h"
#include "import_translate.h"

#include <QHash>
#include <QMap>

namespace arp {
namespace import {

namespace {

/* 校验结论里最多列这么多处问题，其余只报个数。 */
const int kMaxListedErrors = 50;

bool isNumber(const QVariant &value)
{
    bool ok = false;
    value.toString().trimmed().toDouble(&ok);
    return ok;
}

/* 一行按目标表查：主键和必填列（不可空又没有缺省值）要有值，数值列的值要是数。问题写到行和列。 */
void checkRow(const ImportRow &row, int number, QStringList *problems)
{
    const AllowedTable table = row.targetTable();
    const QVector<TargetColumn> columns = targetColumns(table);
    if (columns.isEmpty()) {
        problems->append(importTr("第 %1 行：目标表不认识").arg(number));
        return;
    }
    const QString title = tableTitle(table);
    const QString key = QLatin1String(primaryKeyColumn(table));
    for (int c = 0; c < columns.size(); ++c) {
        const TargetColumn &column = columns.at(c);
        const QVariant value = row.value(column.name);
        if (isBlankValue(value)) {
            if (column.name == key) {
                problems->append(importTr("第 %1 行（%2）：主键列 %3 为空").arg(number).arg(title, column.name));
            } else if (column.required) {
                problems->append(importTr("第 %1 行（%2）：必填列 %3 没有值").arg(number).arg(title, column.name));
            }
        } else if (column.numeric && !isNumber(value)) {
            problems->append(importTr("第 %1 行（%2）：列 %3 的值「%4」不是数")
                                 .arg(number)
                                 .arg(title, column.name, value.toString()));
        }
    }
}

} // namespace

MappingValidationResult MappingValidator::validate(const ImportDocument &document, const ColumnMapper &mapper)
{
    MappingValidationResult result;
    result.ok = true;

    if (document.rows().isEmpty()) {
        result.ok = false;
        result.errors << importTr("没有可导入的数据行");
        return result;
    }

    const QStringList sources = mapper.sourceColumns();
    if (sources.isEmpty()) {
        result.warnings << importTr("未配置列映射，将按源列名直接匹配");
    }

    /* 先按映射改列名，再按目标表查：导入写的就是改过的行（ImportWizard::onStartImport）。 */
    QStringList problems;
    const QList<ImportRow> rows = mapper.mapDocument(document, &problems).rows();
    for (int i = 0; i < rows.size(); ++i) {
        const ImportRow &row = rows.at(i);
        const QString table = QLatin1String(tableName(row.targetTable()));
        if (!isAllowedTableName(table)) {
            problems << importTr("第 %1 行目标表不在白名单").arg(i + 1);
            continue;
        }
        checkRow(row, i + 1, &problems);
    }
    if (!problems.isEmpty()) {
        result.ok = false;
        result.errors = problems.mid(0, kMaxListedErrors);
        if (problems.size() > kMaxListedErrors) {
            result.errors << importTr("还有 %1 处问题没有列出").arg(problems.size() - kMaxListedErrors);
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
