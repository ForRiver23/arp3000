#ifndef ARP_PROTO_DEBUG_SCHEMA_COLUMNS_H
#define ARP_PROTO_DEBUG_SCHEMA_COLUMNS_H

#include "arp/proto_debug/export.h"

namespace arp {
namespace proto_debug {

// 监视记录可以引用的已有表。列名与 oracle_structure.sql 里的标识符一致。
// 这里只收录编号列和规约名列，不收录地址列、口令列和现场名称列。
enum SchemaTable {
    kTableCfgCommPort = 0,
    kTablePortModel = 1,
    kTableProtocols = 2,
    kTableStdProtocol = 3,
    kTableRtNodeInfo = 4,
    kTableCfgSection = 5,
    kSchemaTableCount = 6
};

ARP_PROTO_DEBUG_EXPORT const char* schemaTableName(SchemaTable table);
ARP_PROTO_DEBUG_EXPORT int schemaColumnCount(SchemaTable table);
ARP_PROTO_DEBUG_EXPORT const char* schemaColumnName(SchemaTable table, int index);

// table 或 column 为空、或不在上述白名单中时返回 false。
ARP_PROTO_DEBUG_EXPORT bool isMonitorColumn(const char* table, const char* column);

}  // namespace proto_debug
}  // namespace arp

#endif
