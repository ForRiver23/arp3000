#include "arp/hisstore/history_query.h"

#include "arp/hisstore/store_units.h"

#include <QHash>
#include <QtGlobal>

#include <cstring>

namespace arp {
namespace hisstore {

namespace {

/* 两个点的状态相同：品质相同，值按位相同（NaN 与 NaN 相同）。 */
bool sameState(const HistoryPoint &a, const HistoryPoint &b) {
    const bool sameValue = (qIsNaN(a.value) && qIsNaN(b.value))
                           || std::memcmp(&a.value, &b.value, sizeof(double)) == 0;
    return a.quality == b.quality && sameValue;
}

/*
 * rawRange 的输出：t1 处的承接值（t1 之前含 t1 的最后一个点，时间记为 t1），然后是 (t1, t2) 内的
 * 变化点；与保持的状态相同（品质相同、值按位相同）的点不是变化。points 按时间升序。
 */
void changePoints(const QList<HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                  QList<HistoryPoint> *out) {
    out->clear();
    bool haveCarry = false;
    HistoryPoint carry;
    for (int i = 0; i < points.size(); ++i) {
        if (points.at(i).timeMs <= fromMs) {
            carry = points.at(i);
            haveCarry = true;
        }
    }
    bool haveState = haveCarry;
    HistoryPoint state = carry;
    for (int i = 0; i < points.size(); ++i) {
        const HistoryPoint &point = points.at(i);
        if (point.timeMs <= fromMs || point.timeMs >= toMs) {
            continue;
        }
        if (!haveState || !sameState(state, point)) {
            out->append(point);
        }
        state = point;
        haveState = true;
    }
    if (haveCarry) {
        out->prepend(HistoryPoint(fromMs, carry.value, carry.quality));
    }
}

/* rawRanges 的接收方：按 LINKID 把各段的点接起来（同一登记的段按起点升序到来）。 */
class PointCollector : public SegmentSink {
public:
    bool onSegment(const Segment &segment) override {
        m_points[segment.linkId] += segment.points;
        return true;
    }

    QList<HistoryPoint> points(qint64 linkId) const { return m_points.value(linkId); }

private:
    QHash<qint64, QList<HistoryPoint> > m_points;
};

/* energyDelta 的接收方：逐段把点交给累计器。 */
class EnergySink : public SegmentSink {
public:
    explicit EnergySink(EnergyAccumulator *accumulator)
        : m_accumulator(accumulator)
    {
    }

    bool onSegment(const Segment &segment) override {
        m_accumulator->addAll(segment.points);
        return true;
    }

private:
    EnergyAccumulator *m_accumulator;
};

} // namespace

HistoryQuery::HistoryQuery(HistoryBackend *backend)
    : m_backend(backend)
{
}

bool HistoryQuery::collect(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                           QList<HistoryPoint> *points, QString *error) {
    points->clear();
    /* 读 t1 所在段和它的前一段：前一段提供 t1 之前的承接值。 */
    const qint64 firstSegment = segmentStartOf(storeMode, fromMs) - segmentLengthMs(storeMode);
    QList<Segment> segments;
    if (!m_backend->readSegments(linkId, storeMode, firstSegment, toMs, &segments, error)) {
        return false;
    }
    for (int i = 0; i < segments.size(); ++i) {
        *points += segments.at(i).points;
    }
    return true;
}

bool HistoryQuery::valueAt(qint64 linkId, int storeMode, qint64 timeMs, HistoryPoint *out,
                           bool *found, QString *error) {
    *found = false;
    QList<HistoryPoint> points;
    if (!collect(linkId, storeMode, timeMs, timeMs + 1, &points, error)) {
        return false;
    }
    for (int i = 0; i < points.size(); ++i) {
        if (points.at(i).timeMs > timeMs) {
            break;
        }
        *out = points.at(i);
        *found = true;
    }
    return true;
}

bool HistoryQuery::rawRange(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                            QList<HistoryPoint> *out, QString *error) {
    out->clear();
    if (toMs <= fromMs) {
        *error = QStringLiteral("区间终点必须晚于起点");
        return false;
    }
    QList<HistoryPoint> points;
    if (!collect(linkId, storeMode, fromMs, toMs, &points, error)) {
        return false;
    }
    changePoints(points, fromMs, toMs, out);
    return true;
}

bool HistoryQuery::aggregate(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                             HistoryAggregate *out, QList<TimeInterval> *invalid, QString *error) {
    if (toMs <= fromMs) {
        *error = QStringLiteral("区间终点必须晚于起点");
        return false;
    }
    QList<HistoryPoint> points;
    if (!collect(linkId, storeMode, fromMs, toMs, &points, error)) {
        return false;
    }
    QList<TimeInterval> localInvalid;
    *out = aggregatePoints(points, fromMs, toMs, &localInvalid);
    if (invalid != nullptr) {
        *invalid = localInvalid;
    }
    return true;
}

bool HistoryQuery::energyDelta(qint64 linkId, int storeMode, qint64 t1, qint64 t2,
                               EnergyDelta *out, QString *error) {
    if (t2 <= t1) {
        *error = QStringLiteral("区间终点必须晚于起点");
        return false;
    }
    /* 从 t1 所在段的前一段读起（起点读数可能在前一段），读到 t2（含）。 */
    const qint64 firstSegment = segmentStartOf(storeMode, t1) - segmentLengthMs(storeMode);
    EnergyAccumulator accumulator(t1, t2);
    EnergySink sink(&accumulator);
    if (!m_backend->streamSegments(QList<qint64>() << linkId, storeMode, firstSegment, t2 + 1,
                                   &sink, error)) {
        return false;
    }
    *out = accumulator.result();
    return true;
}

bool HistoryQuery::rawRanges(const QList<SeriesKey> &keys, qint64 fromMs, qint64 toMs,
                             QList<QList<HistoryPoint> > *out, QString *error) {
    out->clear();
    if (toMs <= fromMs) {
        *error = QStringLiteral("区间终点必须晚于起点");
        return false;
    }
    /* 按存储方式分组，每组一次读；读 t1 所在段和它的前一段起，同 collect。 */
    QHash<int, QList<qint64> > linksOfMode;
    for (int i = 0; i < keys.size(); ++i) {
        QList<qint64> &links = linksOfMode[keys.at(i).storeMode];
        if (!links.contains(keys.at(i).linkId)) {
            links.append(keys.at(i).linkId);
        }
    }
    QHash<int, QHash<qint64, QList<HistoryPoint> > > changes;
    for (QHash<int, QList<qint64> >::const_iterator it = linksOfMode.constBegin();
         it != linksOfMode.constEnd(); ++it) {
        const qint64 firstSegment =
            segmentStartOf(it.key(), fromMs) - segmentLengthMs(it.key());
        PointCollector collector;
        if (!m_backend->streamSegments(it.value(), it.key(), firstSegment, toMs, &collector,
                                       error)) {
            return false;
        }
        for (int i = 0; i < it.value().size(); ++i) {
            QList<HistoryPoint> raw;
            changePoints(collector.points(it.value().at(i)), fromMs, toMs, &raw);
            changes[it.key()].insert(it.value().at(i), raw);
        }
    }
    for (int i = 0; i < keys.size(); ++i) {
        out->append(changes.value(keys.at(i).storeMode).value(keys.at(i).linkId));
    }
    return true;
}

} // namespace hisstore
} // namespace arp
