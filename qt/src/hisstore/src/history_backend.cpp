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

SegmentSink::~SegmentSink() {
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

bool HistoryBackend::streamSegments(const QList<qint64> &linkIds, int storeMode, qint64 fromMs,
                                    qint64 toMs, SegmentSink *sink, QString *error) {
    for (int i = 0; i < linkIds.size(); ++i) {
        QList<Segment> segments;
        if (!readSegments(linkIds.at(i), storeMode, fromMs, toMs, &segments, error)) {
            return false;
        }
        for (int s = 0; s < segments.size(); ++s) {
            if (!sink->onSegment(segments.at(s))) {
                return true;
            }
        }
    }
    return true;
}

} // namespace hisstore
} // namespace arp
