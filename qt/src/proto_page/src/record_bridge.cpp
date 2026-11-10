#include "arp/proto_page/record_bridge.h"

namespace arp {
namespace proto_page {

void normalizeRecordForView(MonitorRecord* record) {
    if (record == 0) {
        return;
    }
#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
    proto_debug::retainOriginal(record);
#else
    if (!record->raw.isEmpty() && record->hexText.isEmpty()) {
        record->hexText = formatHexText(record->raw);
    }
#endif
}

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)

MonitorRecord fromDebugRecord(const MonitorRecord& source) {
    MonitorRecord record = source;
    normalizeRecordForView(&record);
    return record;
}

MonitorRecordList fromDebugRecords(const MonitorRecordList& sources) {
    MonitorRecordList rows;
    rows.reserve(sources.size());
    for (int i = 0; i < sources.size(); ++i) {
        rows.append(fromDebugRecord(sources.at(i)));
    }
    return rows;
}

#endif

}  // namespace proto_page
}  // namespace arp
