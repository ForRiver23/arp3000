#include "import_row.h"

namespace arp {
namespace import {

ImportRow::ImportRow()
    : m_targetTable(AllowedTable::RtAnalog)
{
}

ImportRow::ImportRow(AllowedTable targetTable)
    : m_targetTable(targetTable)
{
}

AllowedTable ImportRow::targetTable() const
{
    return m_targetTable;
}

void ImportRow::setTargetTable(AllowedTable table)
{
    m_targetTable = table;
}

void ImportRow::setValue(const QString &column, const QVariant &value)
{
    m_values.insert(column.toUpper(), value);
}

QVariant ImportRow::value(const QString &column) const
{
    return m_values.value(column.toUpper());
}

bool ImportRow::hasColumn(const QString &column) const
{
    return m_values.contains(column.toUpper());
}

QStringList ImportRow::columnNames() const
{
    return m_values.keys();
}

QString ImportRow::primaryKeyValue() const
{
  const QString pk = QLatin1String(primaryKeyColumn(m_targetTable));
  return value(pk).toString();
}

} // namespace import
} // namespace arp
