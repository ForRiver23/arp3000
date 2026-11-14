#include "arp/dbmaint/table_catalog.h"

namespace arp {
namespace dbmaint {

namespace {

#include "table_catalog.inc"

}  // namespace

const CatalogTable *catalogTables(int *count) {
    if (count != nullptr) {
        *count = kCatalogTableCount;
    }
    return kCatalogTables;
}

const CatalogTable *findCatalogTable(const QString &name) {
    for (int i = 0; i < kCatalogTableCount; ++i) {
        if (name == QString::fromUtf8(kCatalogTables[i].name)) {
            return &kCatalogTables[i];
        }
    }
    return nullptr;
}

QString catalogSchemaVersion() {
    return QString::fromLatin1(kCatalogSchemaVersion);
}

QString tableName(const CatalogTable &table) {
    return QString::fromUtf8(table.name);
}

QStringList columnNames(const CatalogTable &table) {
    QStringList names;
    for (int i = 0; i < table.columnCount; ++i) {
        names.append(QString::fromUtf8(table.columns[i].name));
    }
    return names;
}

int columnIndex(const CatalogTable &table, const QString &column) {
    for (int i = 0; i < table.columnCount; ++i) {
        if (column == QString::fromUtf8(table.columns[i].name)) {
            return i;
        }
    }
    return -1;
}

QVector<int> primaryKeyIndexes(const CatalogTable &table) {
    QVector<int> indexes;
    const QString key = QString::fromUtf8(table.primaryKey);
    if (key.isEmpty()) {
        return indexes;
    }
    const QStringList parts = key.split(QLatin1Char(','));
    for (int i = 0; i < parts.size(); ++i) {
        indexes.append(columnIndex(table, parts.at(i)));
    }
    return indexes;
}

}  // namespace dbmaint
}  // namespace arp
