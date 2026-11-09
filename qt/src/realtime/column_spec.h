#ifndef ARP_REALTIME_COLUMN_SPEC_H
#define ARP_REALTIME_COLUMN_SPEC_H

#include <QtGlobal>

namespace arp {

enum class TableKind {
    Analog = 0,
    Digital,
    Power,
    Control,
    Calculation,
    BreakLimit
};

enum class ColumnKind {
    Integer = 0,
    Real,
    Text,
    Time,
    Blob
};

struct ColumnSpec {
    const char *name;
    const char *header;
    ColumnKind kind;
    qint64 integerDefault;
};

struct TableSpec {
    TableKind kind;
    const char *tableName;
    const char *tabTitle;
    const ColumnSpec *columns;
    int columnCount;
};

int tableCount();
const TableSpec &tableSpecAt(int index);
const TableSpec &tableSpec(TableKind kind);
int columnIndex(TableKind kind, const char *name);

int sqlColumnCount(TableKind kind);
const char *sqlColumnAt(TableKind kind, int index);

} // namespace arp

#endif
