#include "arp/hisstore/memory_backend.h"

#include "arp/hisstore/store_units.h"

#include <algorithm>

namespace arp {
namespace hisstore {

MemoryBackend::MemoryBackend() {
}

bool MemoryBackend::writeSegment(const Segment &segment, QString *error) {
    Q_UNUSED(error);
    for (int i = 0; i < m_segments.size(); ++i) {
        const Segment &held = m_segments.at(i);
        if (held.linkId == segment.linkId && held.storeMode == segment.storeMode
            && held.startMs == segment.startMs) {
            m_segments[i] = segment;
            return true;
        }
    }
    m_segments.append(segment);
    return true;
}

bool MemoryBackend::readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                 QList<Segment> *out, QString *error) {
    Q_UNUSED(error);
    out->clear();
    const qint64 length = segmentLengthMs(storeMode);
    for (int i = 0; i < m_segments.size(); ++i) {
        const Segment &segment = m_segments.at(i);
        if (segment.linkId != linkId || segment.storeMode != storeMode) {
            continue;
        }
        if (segment.startMs < toMs && segment.startMs + length > fromMs) {
            out->append(segment);
        }
    }
    std::stable_sort(out->begin(), out->end(),
                     [](const Segment &a, const Segment &b) { return a.startMs < b.startMs; });
    return true;
}

bool MemoryBackend::purgeBefore(int storeMode, qint64 cutoffMs, qint64 *deleted, QString *error) {
    Q_UNUSED(error);
    const qint64 length = segmentLengthMs(storeMode);
    qint64 removed = 0;
    QList<Segment> kept;
    for (int i = 0; i < m_segments.size(); ++i) {
        const Segment &segment = m_segments.at(i);
        const bool expired = segment.storeMode == storeMode && segment.startMs + length <= cutoffMs;
        if (expired) {
            ++removed;
        } else {
            kept.append(segment);
        }
    }
    m_segments = kept;
    if (deleted != nullptr) {
        *deleted = removed;
    }
    return true;
}

bool MemoryBackend::reconnect(QString *error) {
    Q_UNUSED(error);
    return true;
}

QString MemoryBackend::backendName() const {
    return QStringLiteral("memory");
}

int MemoryBackend::segmentCount() const {
    return m_segments.size();
}

} // namespace hisstore
} // namespace arp
