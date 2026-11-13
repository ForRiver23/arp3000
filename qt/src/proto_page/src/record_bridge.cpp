#include "arp/proto_page/record_bridge.h"

namespace arp {
namespace proto_page {

void normalizeRecordForView(MonitorRecord* record) {
    if (record == 0) {
        return;
    }
    proto_debug::retainOriginal(record);
}

}  // namespace proto_page
}  // namespace arp
