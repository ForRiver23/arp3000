#include "column_mapper.h"

namespace arp {
namespace import {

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

void ColumnMapper::setMapping(const QString &sourceColumn, const QString &targetColumn)
{
    mapping_.insert(sourceColumn, targetColumn.toUpper());
}

QString ColumnMapper::targetForSource(const QString &sourceColumn) const
{
    return mapping_.value(sourceColumn);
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
        const QString upper = src.toUpper();
        if (upper == QLatin1String("SIGNAL_ID") || upper.endsWith(QLatin1String("SIGNALID"))) {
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

} // namespace import
} // namespace arp
