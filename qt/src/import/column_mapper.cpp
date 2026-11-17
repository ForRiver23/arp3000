#include "column_mapper.h"

#include "import_document.h"
#include "import_row.h"
#include "import_table_schema.h"
#include "import_translate.h"

namespace arp {
namespace import {

namespace {

/* 只用来分表的列：不按映射改名，也不写进表（见 droppedColumns、targetPart）。 */
bool isRoutingColumn(const QString &column)
{
    return column.compare(QLatin1String("SIGNAL_TYPE"), Qt::CaseInsensitive) == 0
           || column.compare(QLatin1String("TARGET_TABLE"), Qt::CaseInsensitive) == 0;
}

} // namespace

ColumnMapper::ColumnMapper()
{
}

void ColumnMapper::setSourceColumns(const QStringList &columns)
{
    sourceColumns_ = columns;
    mapping_.clear();
}

QStringList ColumnMapper::sourceColumns() const
{
    return sourceColumns_;
}

/* 源列名去掉首尾空白再记：解析器写进行里的列名是去过空白的表头，两边要对得上。 */
void ColumnMapper::setMapping(const QString &sourceColumn, const QString &targetColumn)
{
    mapping_.insert(sourceColumn.trimmed(), targetColumn.trimmed().toUpper());
}

QString ColumnMapper::targetForSource(const QString &sourceColumn) const
{
    return mapping_.value(sourceColumn.trimmed());
}

QMap<QString, QString> ColumnMapper::mappings() const
{
    return mapping_;
}

void ColumnMapper::suggestDefaults(AllowedTable table)
{
    Q_UNUSED(table);
    for (int i = 0; i < sourceColumns_.size(); ++i) {
        const QString src = sourceColumns_.at(i);
        const QString upper = src.trimmed().toUpper();
        if (upper == QLatin1String("SIGNAL_ID")) {
            setMapping(src, QLatin1String(kGenericIdColumn));
        } else if (upper.endsWith(QLatin1String("SIGNALID"))) {
            setMapping(src, upper);
        } else if (upper == QLatin1String("SIGNAL_NAME") || upper.contains(QLatin1String("NAME"))) {
            QString normalized = upper;
            normalized.replace(QLatin1Char('_'), QString());
            setMapping(src, normalized);
        } else {
            setMapping(src, upper);
        }
    }
}

/* 一个源列在某张表里写到哪一列。skip 为真表示映射到空、这一列不导入。 */
QString ColumnMapper::resolvedTarget(const QString &sourceColumn, AllowedTable table,
                                     bool *skip) const
{
    *skip = false;
    if (isRoutingColumn(sourceColumn) || !mapping_.contains(sourceColumn)) {
        return sourceColumn;
    }
    const QString target = mapping_.value(sourceColumn);
    if (target.isEmpty()) {
        *skip = true;
        return QString();
    }
    if (target == QLatin1String(kGenericIdColumn) && *primaryKeyColumn(table) != '\0') {
        return QLatin1String(primaryKeyColumn(table));
    }
    if (target == QLatin1String(kGenericNameColumn) && *signalNameColumn(table) != '\0') {
        return QLatin1String(signalNameColumn(table));
    }
    return target;
}

ImportRow ColumnMapper::mapRow(const ImportRow &row, QStringList *conflicts) const
{
    if (sourceColumns_.isEmpty()) {
        return row;
    }
    ImportRow mapped(row.targetTable());
    QMap<QString, QString> writer; // 目标列 → 写它的源列，冲突时说明用
    const QStringList columns = row.columnNames();
    for (int i = 0; i < columns.size(); ++i) {
        const QString &source = columns.at(i);
        bool skip = false;
        const QString target = resolvedTarget(source, row.targetTable(), &skip);
        if (skip) {
            continue;
        }
        const QVariant value = row.value(source);
        if (!mapped.hasColumn(target) || isBlankValue(mapped.value(target))) {
            mapped.setValue(target, value);
            writer.insert(target, source);
            continue;
        }
        if (!isBlankValue(value)
            && mapped.value(target).toString().trimmed() != value.toString().trimmed()
            && conflicts != nullptr) {
            conflicts->append(importTr("源列 %1、%2 都写到 %3，值不同")
                                  .arg(writer.value(target), source, target));
        }
    }
    return mapped;
}

ImportDocument ColumnMapper::mapDocument(const ImportDocument &document,
                                         QStringList *problems) const
{
    ImportDocument mapped;
    mapped.setSourceKind(document.sourceKind());
    mapped.setSourcePath(document.sourcePath());
    mapped.setSourceColumns(document.sourceColumns());
    const QList<ImportRow> rows = document.rows();
    for (int i = 0; i < rows.size(); ++i) {
        QStringList conflicts;
        mapped.appendRow(mapRow(rows.at(i), &conflicts), document.note(i));
        if (problems != nullptr) {
            for (int c = 0; c < conflicts.size(); ++c) {
                problems->append(importTr("第 %1 行：%2").arg(i + 1).arg(conflicts.at(c)));
            }
        }
    }
    return mapped;
}

} // namespace import
} // namespace arp
