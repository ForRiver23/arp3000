#ifndef ARP_DBMAINT_SCHEMA_H
#define ARP_DBMAINT_SCHEMA_H

#include <QString>
#include <QStringList>
#include <QVector>

namespace arp {
namespace dbmaint {

enum ColumnKind {
    ColumnNumber = 0,
    ColumnText = 1,
    ColumnDate = 2
};

enum TableRole {
    TableRoleConfig = 1,
    TableRoleHistory = 2,
    TableRoleUpgrade = 4,
    TableRoleBackup = 8
};

struct ColumnSpec {
    const char *sqlName;
    const char *header;
    int kind;
};

struct TableSpec {
    const char *sqlName;
    const char *title;
    const ColumnSpec *columns;
    int columnCount;
    const char *primaryKey;
    int role;
};

enum CleanupKind {
    CleanupOlderThan = 1,
    CleanupClosedOlderThan = 2,
    CleanupUnsavedOlderThan = 3,
    CleanupCatalogOnly = 4
};

struct CleanupSpec {
    const char *table;
    const char *timeColumn;
    int kind;
    const char *title;
    const char *note;
};

const TableSpec *allTables(int *count);
const TableSpec *findTable(const QString &sqlName);
QVector<const TableSpec *> tablesWithRole(int role);
bool isKnownTable(const QString &sqlName);
QStringList knownTableNames();

const CleanupSpec *cleanupSpecs(int *count);
QString columnHeader(const ColumnSpec &column);
QString tableTitle(const TableSpec &table);
QString cleanupTitle(const CleanupSpec &spec);
QString cleanupNote(const CleanupSpec &spec);
QString timeColumnHeader(const QString &sqlName);

bool isSafeIdent(const QString &name);
const ColumnSpec *findColumn(const TableSpec &table, const QString &sqlName);

} // namespace dbmaint
} // namespace arp

#endif
