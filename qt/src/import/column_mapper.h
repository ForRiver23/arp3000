#ifndef ARP_COLUMN_MAPPER_H
#define ARP_COLUMN_MAPPER_H

#include "import_allowed_tables.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace arp {
namespace import {

class ColumnMapper {
public:
    ColumnMapper();

    void setSourceColumns(const QStringList &columns);
    QStringList sourceColumns() const;

    void setMapping(const QString &sourceColumn, const QString &targetColumn);
    QString targetForSource(const QString &sourceColumn) const;
    QMap<QString, QString> mappings() const;

    void suggestDefaults(AllowedTable table);

private:
    QStringList sourceColumns_;
    QMap<QString, QString> mapping_;
};

} // namespace import
} // namespace arp

#endif
