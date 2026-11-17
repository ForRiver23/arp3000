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

bool positive(const QVariant &value)
{
    bool ok = false;
    const double number = value.toString().trimmed().toDouble(&ok);
    return ok && number > 0;
}

QString integerText(const QVariant &value)
{
    return QString::number(static_cast<qlonglong>(value.toString().trimmed().toDouble()));
}

/* 规约地址：同一装置（UNITID）、同一张点表里，104 的信息体地址（POINTID）、Modbus 的寄存器（SEQINNODE）、
 * 103 的 CPU 地址加 FUN、INF 不能重复，否则两个点读到的是同一个值。0 和空不算（这台装置的规约不用这一列）。
 * 只查本文件里的行，库里已有的点不在这里比。 */
void checkAddresses(const QList<ImportRow> &rows, QStringList *problems)
{
    QHash<QString, int> first;
    for (int i = 0; i < rows.size(); ++i) {
        const ImportRow &row = rows.at(i);
        const AllowedTable table = row.targetTable();
        if (table != AllowedTable::RtAnalog && table != AllowedTable::RtDigital
            && table != AllowedTable::RtPower) {
            continue;
        }
        const QVariant unit = row.value(QLatin1String("UNITID"));
        if (isBlankValue(unit)) {
            continue;
        }
        const QString scope = QLatin1String(tableName(table)) + QLatin1Char('|') + integerText(unit)
                              + QLatin1Char('|');
        QStringList keys;
        QStringList labels;
        const QVariant point = row.value(QLatin1String("POINTID"));
        if (positive(point)) {
            keys << scope + QLatin1String("POINTID=") + integerText(point);
            labels << importTr("信息体地址 POINTID %1").arg(integerText(point));
        }
        const QVariant seq = row.value(QLatin1String("SEQINNODE"));
        if (positive(seq)) {
            keys << scope + QLatin1String("SEQINNODE=") + integerText(seq);
            labels << importTr("寄存器 SEQINNODE %1").arg(integerText(seq));
        }
        const QVariant fun = row.value(QLatin1String("FUN"));
        const QVariant inf = row.value(QLatin1String("INF"));
        if (positive(fun) || positive(inf)) {
            const QString cpu = integerText(row.value(QLatin1String("CPUADR")));
            const QString address = cpu + QLatin1Char('/') + integerText(fun) + QLatin1Char('/')
                                    + integerText(inf);
            keys << scope + QLatin1String("CPUADR/FUN/INF=") + address;
            labels << importTr("CPUADR/FUN/INF %1").arg(address);
        }
        for (int k = 0; k < keys.size(); ++k) {
            const QHash<QString, int>::const_iterator seen = first.constFind(keys.at(k));
            if (seen != first.constEnd()) {
                problems->append(importTr("第 %1 行（%2）：装置 %3 里%4 与第 %5 行重复")
                                     .arg(i + 1)
                                     .arg(tableTitle(table), integerText(unit), labels.at(k))
                                     .arg(seen.value() + 1));
            } else {
                first.insert(keys.at(k), i);
            }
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
    checkAddresses(rows, &problems);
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
