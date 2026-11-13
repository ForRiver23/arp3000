#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

QString formatHexText(const QByteArray& raw) {
    return proto_debug::formatHex(raw);
}

MonitorRecord makeEmptyRecord() {
    return MonitorRecord();
}

}  // namespace proto_page
}  // namespace arp
