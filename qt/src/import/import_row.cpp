#include "import_row.h"

namespace arp {
namespace import {

ImportRow::ImportRow()
    : targetTable_(AllowedTable::RtAnalog)
{
}

ImportRow::ImportRow(AllowedTable targetTable)
    : targetTable_(targetTable)
{
}

AllowedTable ImportRow::targetTable() const
{
    return targetTable_;
}

void ImportRow::setTargetTable(AllowedTable table)
{
    targetTable_ = table;
}

void ImportRow::setValue(const QString &column, const QVariant &value)
{
    values_.insert(column.toUpper(), value);
}

QVariant ImportRow::value(const QString &column) const
{
    return values_.value(column.toUpper());
}

bool ImportRow::hasColumn(const QString &column) const
{
    return values_.contains(column.toUpper());
}

QStringList ImportRow::columnNames() const
{
    return values_.keys();
}

QString ImportRow::primaryKeyValue() const
{
  const QString pk = QLatin1String(primaryKeyColumn(targetTable_));
  return value(pk).toString();
}

} // namespace import
} // namespace arp
