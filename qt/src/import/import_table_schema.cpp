#include "import_table_schema.h"

#include "import_translate.h"

#include "arp/dbmaint/table_catalog.h"

namespace arp {
namespace import {

bool isBlankValue(const QVariant &value)
{
    return !value.isValid() || value.isNull() || value.toString().trimmed().isEmpty();
}

QVector<TargetColumn> targetColumns(AllowedTable table)
{
    QVector<TargetColumn> columns;
    const arp::dbmaint::CatalogTable *catalog =
        arp::dbmaint::findCatalogTable(QLatin1String(tableName(table)));
    if (catalog == nullptr) {
        return columns;
    }
    for (int i = 0; i < catalog->columnCount; ++i) {
        const arp::dbmaint::CatalogColumn &column = catalog->columns[i];
        TargetColumn target;
        target.name = QLatin1String(column.name);
        target.required = column.notNull && !column.hasDefault;
        target.numeric = column.type == arp::dbmaint::ColumnTypeNumber
                         || column.type == arp::dbmaint::ColumnTypeFloat;
        columns.append(target);
    }
    return columns;
}

bool isTargetColumn(AllowedTable table, const QString &column)
{
    const arp::dbmaint::CatalogTable *catalog =
        arp::dbmaint::findCatalogTable(QLatin1String(tableName(table)));
    return catalog != nullptr && arp::dbmaint::columnIndex(*catalog, column.toUpper()) >= 0;
}

QString tableTitle(AllowedTable table)
{
    switch (table) {
    case AllowedTable::CfgUnitModel:
        return importTr("装置模板");
    case AllowedTable::LdTable61850:
        return importTr("逻辑设备");
    case AllowedTable::VarAssocTable61850:
        return importTr("变量关联");
    case AllowedTable::RtAnalog:
        return importTr("遥测");
    case AllowedTable::RtDigital:
        return importTr("遥信");
    case AllowedTable::RtControl:
        return importTr("遥控");
    case AllowedTable::RtPower:
        return importTr("遥脉");
    case AllowedTable::ArpSet:
        return importTr("遥设");
    }
    return QString();
}

ImportRow targetPart(const ImportRow &row)
{
    ImportRow part(row.targetTable());
    const QStringList columns = row.columnNames();
    for (int i = 0; i < columns.size(); ++i) {
        const QVariant value = row.value(columns.at(i));
        if (!isBlankValue(value) && isTargetColumn(row.targetTable(), columns.at(i))) {
            part.setValue(columns.at(i), value);
        }
    }
    return part;
}

QStringList droppedColumns(const ImportRow &row)
{
    QStringList dropped;
    const QStringList columns = row.columnNames();
    for (int i = 0; i < columns.size(); ++i) {
        if (columns.at(i) == QLatin1String("SIGNAL_TYPE")) {
            continue;
        }
        if (!isBlankValue(row.value(columns.at(i))) && !isTargetColumn(row.targetTable(), columns.at(i))) {
            dropped.append(columns.at(i));
        }
    }
    return dropped;
}

} // namespace import
} // namespace arp
