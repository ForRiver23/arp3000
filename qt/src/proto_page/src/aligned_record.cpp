#include "arp/proto_page/aligned_record.h"

namespace arp {
namespace proto_page {

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)

QString formatHexText(const QByteArray& raw) {
    return proto_debug::formatHex(raw);
}

MonitorRecord makeEmptyRecord() {
    return MonitorRecord();
}

#else

DualNetChannel::DualNetChannel() {
    clear();
}

void DualNetChannel::clear() {
    bDoubleNet = -1;
    abFlag = -1;
    card1Status = -1;
    card2Status = -1;
    boundNet = -1;
    ifOpened = -1;
}

MonitorRecord::MonitorRecord()
    : time(),
      direction(kDirReceive),
      module(kModuleFrontProtocol),
      dualNet(),
      category(kCatRaw),
      raw(),
      hexText() {
}

QString formatHexText(const QByteArray& raw) {
    static const char kDigits[] = "0123456789ABCDEF";
    QString text;
    const int size = raw.size();
    if (size <= 0) {
        return text;
    }
    text.reserve(size * 3);
    for (int i = 0; i < size; ++i) {
        if (i > 0) {
            text.append(QLatin1Char(' '));
        }
        const unsigned char byte = static_cast<unsigned char>(raw.at(i));
        text.append(QLatin1Char(kDigits[byte >> 4]));
        text.append(QLatin1Char(kDigits[byte & 0x0F]));
    }
    return text;
}

MonitorRecord makeEmptyRecord() {
    return MonitorRecord();
}

#endif

}  // namespace proto_page
}  // namespace arp
