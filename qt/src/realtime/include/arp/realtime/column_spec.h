#ifndef ARP_REALTIME_COLUMN_SPEC_H
#define ARP_REALTIME_COLUMN_SPEC_H

#include "arp/realtime/export.h"

#include <QtGlobal>

namespace arp {
namespace realtime {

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

ARP_REALTIME_EXPORT int tableCount();
ARP_REALTIME_EXPORT const TableSpec &tableSpecAt(int index);
ARP_REALTIME_EXPORT const TableSpec &tableSpec(TableKind kind);
ARP_REALTIME_EXPORT int columnIndex(TableKind kind, const char *name);

ARP_REALTIME_EXPORT int sqlColumnCount(TableKind kind);
ARP_REALTIME_EXPORT const char *sqlColumnAt(TableKind kind, int index);

// 监视页（遥测、遥信、遥脉）默认只显示下面这些列，其余列隐藏，表头右键可勾选显示。
// 控制页、计算量页和越限告警页不在此列，所有列都显示。
ARP_REALTIME_EXPORT bool isMonitorTable(TableKind kind);
ARP_REALTIME_EXPORT bool defaultVisibleColumn(TableKind kind, const char *name);
// 限值列：遥测的告警限值和死区。不作为默认列，鼠标放在实时值或越限单元格上悬浮列出。
ARP_REALTIME_EXPORT bool isLimitColumn(TableKind kind, const char *name);

} // namespace realtime
} // namespace arp

#endif
