#ifndef ARP_IMPORT_ROW_H
#define ARP_IMPORT_ROW_H

#include "import_allowed_tables.h"

#include <QMap>
#include <QVariant>
#include <QString>

namespace arp {
namespace import {

class ImportRow {
public:
    ImportRow();
    explicit ImportRow(AllowedTable targetTable);

    AllowedTable targetTable() const;
    void setTargetTable(AllowedTable table);

    void setValue(const QString &column, const QVariant &value);
    QVariant value(const QString &column) const;
    bool hasColumn(const QString &column) const;
    QStringList columnNames() const;

    QString primaryKeyValue() const;

private:
    AllowedTable m_targetTable;
    QMap<QString, QVariant> m_values;
};

} // namespace import
} // namespace arp

#endif
