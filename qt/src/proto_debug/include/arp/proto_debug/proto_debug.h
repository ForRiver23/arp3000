#ifndef ARP_PROTO_DEBUG_H
#define ARP_PROTO_DEBUG_H

// 报文监视，不是规约栈。
// IEC 103、IEC 104、Modbus RTU、Modbus TCP、CAN 仍由已有端口和 PROTOCOLS 承担。
// 不在这里建立规约类，也不建立 61850 的 IED 或逻辑节点。

#include "schema_columns.h"
#include "monitor_types.h"
#include "debug_filter.h"
#include "debug_ring_buffer.h"

#endif
