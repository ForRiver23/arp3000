#include "arp/hisstore/history_query.h"

#include "arp/hisstore/store_units.h"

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
    /* 只输出变化点：与保持的状态相同（品质相同、值按位相同）的点不是变化。 */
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

} // namespace hisstore
} // namespace arp
