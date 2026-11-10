#include "arp/hisstore/history_backend.h"

namespace arp {
namespace hisstore {

Segment::Segment()
    : linkId(0)
    , storeMode(0)
    , startMs(0)
    , periodMs(0)
    , energy(false)
{
}

HistoryBackend::HistoryBackend() {
}

HistoryBackend::~HistoryBackend() {
}

} // namespace hisstore
} // namespace arp
