#ifndef ARP_IMPORT_MEMORY_DB_H
#define ARP_IMPORT_MEMORY_DB_H

#include "import_row.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QVector>

namespace arp {
namespace import {

class ImportMemoryDb {
public:
    ImportMemoryDb();

    void clear();

    bool beginTransaction();
    bool commit();
    void rollback();

    bool upsertRow(const ImportRow &row, QString *errorMessage);
    bool removeRow(AllowedTable table, const QString &pkValue, QString *errorMessage);

    QList<ImportRow> rows(AllowedTable table) const;
    int rowCount(AllowedTable table) const;
    bool contains(AllowedTable table, const QString &pkValue) const;

    QVector<AllowedTable> tablesWithData() const;

private:
    typedef QHash<QString, ImportRow> RowMap;

    QHash<int, RowMap> m_tables;
    QHash<int, RowMap> m_snapshot;
    bool m_inTransaction;

    RowMap &tableMap(AllowedTable table);
    const RowMap &tableMap(AllowedTable table) const;
    static QString normalizePk(const QString &pk);
};

} // namespace import
} // namespace arp

#endif
