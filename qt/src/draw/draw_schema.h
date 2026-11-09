#ifndef DRAW_SCHEMA_H
#define DRAW_SCHEMA_H

namespace draw {

enum ColumnKind {
    ColNumber = 0,
    ColText = 1,
    ColDate = 2,
    ColBlob = 3
};

struct ColumnDef {
    const char* name;
    int kind;
    int notNull;
    int primaryKey;
    int maxLen;
};

struct TableDef {
    const char* name;
    const ColumnDef* columns;
    int columnCount;
};

int table_count();
const TableDef* table_at(int index);
const TableDef* find_table(const char* name);
const ColumnDef* find_column(const TableDef* table, const char* name);

}

#endif
