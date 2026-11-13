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

bool HistoryBackend::writeSegments(const QList<Segment> &segments, QString *error) {
    for (int i = 0; i < segments.size(); ++i) {
        if (!writeSegment(segments.at(i), error)) {
            return false;
        }
    }
    return true;
}

} // namespace hisstore
} // namespace arp
