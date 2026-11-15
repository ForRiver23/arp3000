#include "prefetch_backend.h"

#include "arp/hisstore/store_units.h"

#include <QObject>

namespace arp {
namespace report {

PrefetchBackend::PrefetchBackend(hisstore::HistoryBackend *source)
    : m_source(source)
{
}

bool PrefetchBackend::prefetch(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs, QString *error)
{
    Cached cached;
    cached.fromSegment = hisstore::segmentStartOf(storeMode, fromMs);
    cached.toMs = toMs;
    if (!m_source->readSegments(linkId, storeMode, fromMs, toMs, &cached.segments, error)) {
        return false;
    }
    m_cache.insert(qMakePair(linkId, storeMode), cached);
    return true;
}

namespace {

/* prefetchMany 的接收方：按 LINKID 把段放进各自的缓存。 */
class CacheFiller : public hisstore::SegmentSink {
public:
    explicit CacheFiller(QHash<qint64, QList<hisstore::Segment> > *segments)
        : m_segments(segments)
    {
    }

    bool onSegment(const hisstore::Segment &segment) override
    {
        (*m_segments)[segment.linkId].append(segment);
        return true;
    }

private:
    QHash<qint64, QList<hisstore::Segment> > *m_segments;
};

} // namespace

bool PrefetchBackend::prefetchMany(const QList<qint64> &linkIds, int storeMode, qint64 fromMs, qint64 toMs,
                                   QString *error)
{
    QHash<qint64, QList<hisstore::Segment> > segments;
    CacheFiller filler(&segments);
    if (!m_source->streamSegments(linkIds, storeMode, fromMs, toMs, &filler, error)) {
        return false;
    }
    for (int i = 0; i < linkIds.size(); ++i) {
        Cached cached;
        cached.fromSegment = hisstore::segmentStartOf(storeMode, fromMs);
        cached.toMs = toMs;
        cached.segments = segments.value(linkIds.at(i));
        m_cache.insert(qMakePair(linkIds.at(i), storeMode), cached);
    }
    return true;
}

bool PrefetchBackend::writeSegment(const hisstore::Segment &, QString *error)
{
    *error = QObject::tr("报表的历史读缓存是只读的。");
    return false;
}

bool PrefetchBackend::readSegments(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                                   QList<hisstore::Segment> *out, QString *error)
{
    const QHash<QPair<qint64, int>, Cached>::const_iterator it = m_cache.constFind(qMakePair(linkId, storeMode));
    const qint64 fromSegment = hisstore::segmentStartOf(storeMode, fromMs);
    if (it == m_cache.constEnd() || fromSegment < it->fromSegment || toMs > it->toMs) {
        return m_source->readSegments(linkId, storeMode, fromMs, toMs, out, error);
    }
    out->clear();
    for (int i = 0; i < it->segments.size(); ++i) {
        const hisstore::Segment &segment = it->segments.at(i);
        if (segment.startMs >= fromSegment && segment.startMs < toMs) {
            out->append(segment);
        }
    }
    return true;
}

bool PrefetchBackend::purgeBefore(int, qint64, qint64 *, QString *error)
{
    *error = QObject::tr("报表的历史读缓存是只读的。");
    return false;
}

bool PrefetchBackend::reconnect(QString *error)
{
    m_cache.clear();
    return m_source->reconnect(error);
}

QString PrefetchBackend::backendName() const
{
    return QStringLiteral("report-prefetch(") + m_source->backendName() + QLatin1Char(')');
}

} // namespace report
} // namespace arp
