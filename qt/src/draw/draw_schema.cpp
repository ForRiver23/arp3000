#include "draw_schema.h"

#include <cstring>

namespace draw {

namespace {

#include "table_defs.inc"

}

int table_count() {
    return kTableCount;
}

const TableDef* table_at(int index) {
    if (index < 0 || index >= kTableCount) {
        return 0;
    }
    return &kTables[index];
}

const TableDef* find_table(const char* name) {
    if (!name) {
        return 0;
    }
    for (int i = 0; i < kTableCount; ++i) {
        if (std::strcmp(kTables[i].name, name) == 0) {
            return &kTables[i];
        }
    }
    return 0;
}

const ColumnDef* find_column(const TableDef* table, const char* name) {
    if (!table || !name) {
        return 0;
    }
    for (int i = 0; i < table->columnCount; ++i) {
        if (std::strcmp(table->columns[i].name, name) == 0) {
            return &table->columns[i];
        }
    }
    return 0;
}

}
