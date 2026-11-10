#ifndef ARP_PROTO_PAGE_RECORD_BRIDGE_H
#define ARP_PROTO_PAGE_RECORD_BRIDGE_H

#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

// 只读展示：补齐十六进制列，不修改原始字节。
void normalizeRecordForView(MonitorRecord* record);

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
MonitorRecord fromDebugRecord(const MonitorRecord& source);
MonitorRecordList fromDebugRecords(const MonitorRecordList& sources);
#endif

}  // namespace proto_page
}  // namespace arp

#endif
