#include "arp/trend/curve_geometry.h"

#include "arp/hisstore/bucket_aggregate.h"

#include <QDateTime>
#include <QVector>

#include <cmath>
#include <limits>

namespace arp {
namespace trend {
namespace {

const qint64 kMsPerDay = 86400000;

bool good(const hisstore::HistoryPoint &point) { return arp::trend::isGoodPoint(point); }

/* 把 ±Inf 替换为 NaN（保持正常有限值零拷贝），确保 hisstore 聚合把 ±Inf 视为不可用。 */
const QList<hisstore::HistoryPoint> &sanitizeNonFinite(
    const QList<hisstore::HistoryPoint> &points, QList<hisstore::HistoryPoint> *scratch) {
    for (int i = 0; i < points.size(); ++i) {
        const double value = points.at(i).value;
        if (!std::isfinite(value) && value == value) {
            *scratch = points;
            const double nan = std::numeric_limits<double>::quiet_NaN();
            for (int j = i; j < scratch->size(); ++j) {
                if (!std::isfinite(scratch->at(j).value)) {
                    (*scratch)[j].value = nan;
                }
            }
            return *scratch;
        }
    }
    return points;
}

/* 区间开头的值：不晚于 fromMs 的最后一个点的下标；之前没有点时从第一个点起。 */
int firstIndex(const QList<hisstore::HistoryPoint> &points, qint64 fromMs) {
    return qMax(0, upperIndex(points, fromMs) - 1);
}

/*
 * 把一个连续段的像素点按像素列收窄：同一列里只留第一个、最小、最大、最后一个（按出现的先后）。
 * 竖向的起伏和列与列之间的连线都不变，所以画出来与逐点画相同。
 */
class ColumnReducer {
public:
    explicit ColumnReducer(QPolygonF *out) : m_out(out) {}

    void add(const QPointF &point) {
        const qint64 column = static_cast<qint64>(std::floor(point.x()));
        if (m_count > 0 && column != m_column) {
            flush();
        }
        if (m_count == 0) {
            m_column = column;
            m_first = m_min = m_max = point;
            m_minAt = m_maxAt = 0;
        } else {
            if (point.y() < m_min.y()) {
                m_min = point;
                m_minAt = m_count;
            }
            if (point.y() > m_max.y()) {
                m_max = point;
                m_maxAt = m_count;
            }
        }
        m_last = point;
        ++m_count;
    }

    void flush() {
        if (m_count == 0) {
            return;
        }
        const int lastAt = m_count - 1;
        *m_out << m_first;
        const bool minFirst = m_minAt <= m_maxAt;
        const QPointF middle[] = {minFirst ? m_min : m_max, minFirst ? m_max : m_min};
        const int middleAt[] = {minFirst ? m_minAt : m_maxAt, minFirst ? m_maxAt : m_minAt};
        for (int i = 0; i < 2; ++i) {
            if (middleAt[i] != 0 && middleAt[i] != lastAt &&
                (i == 0 || middleAt[1] != middleAt[0])) {
                *m_out << middle[i];
            }
        }
        if (lastAt > 0) {
            *m_out << m_last;
        }
        m_count = 0;
    }

private:
    QPolygonF *m_out;
    qint64 m_column = 0;
    int m_count = 0;
    QPointF m_first;
    QPointF m_min;
    QPointF m_max;
    QPointF m_last;
    int m_minAt = 0;
    int m_maxAt = 0;
};

}  // namespace

int upperIndex(const QList<hisstore::HistoryPoint> &points, qint64 timeMs) {
    int low = 0;
    int high = points.size();
    while (low < high) {
        const int middle = low + (high - low) / 2;
        if (points.at(middle).timeMs <= timeMs) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

QList<QList<QPointF> > curveRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                 qint64 toMs, LineStyle style) {
    QList<QList<QPointF> > runs;
    QList<QPointF> run;
    bool inRun = false;
    double lastValue = 0.0;
    for (int i = firstIndex(points, fromMs); i < points.size(); ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (point.timeMs >= toMs) {
            break;
        }
        const qint64 at = qMax(point.timeMs, fromMs);
        if (!good(point)) {
            if (inRun) {
                run << QPointF(at, lastValue);
                runs << run;
                run.clear();
                inRun = false;
            }
            continue;
        }
        if (!inRun) {
            run << QPointF(at, point.value);
            inRun = true;
        } else if (style == LineStyle::Step) {
            run << QPointF(at, lastValue) << QPointF(at, point.value);
        } else {
            run << QPointF(at, point.value);
        }
        lastValue = point.value;
    }
    if (inRun) {
        run << QPointF(toMs, lastValue);
        runs << run;
    }
    return runs;
}

QList<QPolygonF> pixelRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                           LineStyle style, const QRectF &area, double low, double high) {
    QList<QPolygonF> runs;
    if (toMs <= fromMs || !std::isfinite(low) || !std::isfinite(high) || !(high > low)) {
        return runs;
    }
    const double xScale = area.width() / static_cast<double>(toMs - fromMs);
    const double yScale = area.height() / (high - low);
    if (!std::isfinite(xScale) || !std::isfinite(yScale)) {
        return runs;
    }
    const auto xOf = [&area, fromMs, xScale](qint64 timeMs) {
        return area.left() + static_cast<double>(timeMs - fromMs) * xScale;
    };
    QPolygonF run;
    ColumnReducer reducer(&run);
    bool inRun = false;
    double lastY = 0.0;
    for (int i = firstIndex(points, fromMs); i < points.size(); ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (point.timeMs >= toMs) {
            break;
        }
        const double x = xOf(qMax(point.timeMs, fromMs));
        if (!good(point)) {
            if (inRun) {
                reducer.add(QPointF(x, lastY));
                reducer.flush();
                runs << run;
                run.clear();
                inRun = false;
            }
            continue;
        }
        const double y = area.bottom() - (point.value - low) * yScale;
        if (inRun && style == LineStyle::Step) {
            reducer.add(QPointF(x, lastY));
        }
        reducer.add(QPointF(x, y));
        inRun = true;
        lastY = y;
    }
    if (inRun) {
        reducer.add(QPointF(xOf(toMs), lastY));
        reducer.flush();
        runs << run;
    }
    return runs;
}

QPolygonF pixelPoints(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                      const QRectF &area, double low, double high) {
    QPolygonF out;
    if (toMs <= fromMs || !std::isfinite(low) || !std::isfinite(high) || !(high > low)) {
        return out;
    }
    const double xScale = area.width() / static_cast<double>(toMs - fromMs);
    const double yScale = area.height() / (high - low);
    if (!std::isfinite(xScale) || !std::isfinite(yScale)) {
        return out;
    }
    ColumnReducer reducer(&out);
    for (int i = upperIndex(points, fromMs - 1); i < points.size(); ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (point.timeMs >= toMs) {
            break;
        }
        if (good(point)) {
            reducer.add(QPointF(area.left() + static_cast<double>(point.timeMs - fromMs) * xScale,
                                area.bottom() - (point.value - low) * yScale));
        }
    }
    reducer.flush();
    return out;
}

QList<hisstore::TimeInterval> curveGaps(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                        qint64 toMs) {
    QList<hisstore::TimeInterval> gaps;
    QList<hisstore::HistoryPoint> clean;
    hisstore::aggregatePoints(sanitizeNonFinite(points, &clean), fromMs, toMs, &gaps);
    return gaps;
}

bool valueRange(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                double *low, double *high) {
    bool any = false;
    for (int i = firstIndex(points, fromMs); i < points.size() && points.at(i).timeMs < toMs; ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (!good(point)) {
            continue;
        }
        *low = any ? qMin(*low, point.value) : point.value;
        *high = any ? qMax(*high, point.value) : point.value;
        any = true;
    }
    return any;
}

hisstore::HistoryPoint pointAt(const QList<hisstore::HistoryPoint> &points, qint64 timeMs,
                               bool *found) {
    const int index = upperIndex(points, timeMs) - 1;
    *found = index >= 0;
    return *found ? points.at(index) : hisstore::HistoryPoint();
}

QList<EnvelopeColumn> envelope(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                               qint64 toMs, int columns) {
    QList<EnvelopeColumn> out;
    if (columns <= 0 || toMs <= fromMs) {
        return out;
    }
    // 每列一个桶，hisstore 的 aggregateBuckets 一遍扫完；列宽为 0（列数多于毫秒数）的列没有数据。
    const double width = static_cast<double>(toMs - fromMs) / columns;
    QList<qint64> starts;
    QList<int> bucketOf;
    for (int c = 0; c < columns; ++c) {
        EnvelopeColumn column;
        column.startMs = fromMs + static_cast<qint64>(width * c);
        column.endMs = c + 1 == columns ? toMs : fromMs + static_cast<qint64>(width * (c + 1));
        bucketOf << (column.endMs > column.startMs ? starts.size() : -1);
        if (column.endMs > column.startMs) {
            starts << column.startMs;
        }
        out << column;
    }
    QList<hisstore::HistoryPoint> clean;
    const QVector<hisstore::BucketStats> buckets =
        hisstore::aggregateBuckets(sanitizeNonFinite(points, &clean), starts, toMs, nullptr);
    for (int c = 0; c < out.size(); ++c) {
        const int b = bucketOf.at(c);
        if (b < 0 || b >= buckets.size()) {
            continue;
        }
        const hisstore::HistoryAggregate &aggregate = buckets.at(b).aggregate;
        const bool finite = std::isfinite(aggregate.minValue) && std::isfinite(aggregate.maxValue) &&
                            std::isfinite(aggregate.avgValue);
        out[c].valid = aggregate.hasValue && finite;
        out[c].minimum = finite ? aggregate.minValue : 0.0;
        out[c].maximum = finite ? aggregate.maxValue : 0.0;
        out[c].average = finite ? aggregate.avgValue : 0.0;
    }
    return out;
}

void niceRange(double low, double high, double *outLow, double *outHigh, double *step) {
    if (!std::isfinite(low) || !std::isfinite(high)) {
        low = 0.0;
        high = 1.0;
    }
    if (low > high) {
        qSwap(low, high);
    }
    // 数据都不小于 0 时纵轴不往负数延（电量、功率这类从 0 起的量）。
    const bool nonNegative = low >= 0.0;
    const double scale = qMax(qAbs(low), qAbs(high));
    const double minSpan = qMax(1e-9, scale * 1e-12);
    const double span = high - low;
    if (!(high > low)) {
        const double pad = qAbs(low) > 1e-9 ? qAbs(low) * 0.1 : 1.0;
        if (std::isfinite(low - pad) && std::isfinite(high + pad) && (high + pad) > (low - pad)) {
            low -= pad;
            high += pad;
        }
    } else if (std::isfinite(span) && span < minSpan) {
        // 近常值大数（如 1e9 的 ULP 抖动）强制扩到有效最小跨度，避免步长小于 0.5 ULP 无法推进。
        const double mid = low + span * 0.5;
        const double half = minSpan * 0.5;
        if (std::isfinite(mid - half) && std::isfinite(mid + half)) {
            low = mid - half;
            high = mid + half;
        }
    }
    const double expandedSpan = high - low;
    double raw = 0.0;
    if (std::isfinite(expandedSpan)) {
        const double margin = expandedSpan * 0.05;
        if (std::isfinite(low - margin) && std::isfinite(high + margin)) {
            low -= margin;
            high += margin;
        }
        const double finalSpan = high - low;
        raw = std::isfinite(finalSpan) ? finalSpan / 5.0 : (high * 0.5 - low * 0.5) * 0.4;
    } else {
        raw = (high * 0.5 - low * 0.5) * 0.4;
    }
    if (!std::isfinite(raw) || !(raw > 0.0)) {
        low = 0.0;
        high = 1.0;
        raw = 0.2;
    }
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double fraction = raw / magnitude;
    const double nice = fraction <= 1.0   ? 1.0
                        : fraction <= 2.0 ? 2.0
                        : fraction <= 5.0 ? 5.0
                                          : 10.0;
    double computedStep = nice * magnitude;
    double computedLow = std::floor(low / computedStep) * computedStep;
    double computedHigh = std::ceil(high / computedStep) * computedStep;
    if (!std::isfinite(computedLow)) {
        computedLow = low;
    }
    if (!std::isfinite(computedHigh)) {
        computedHigh = high;
    }
    if (nonNegative && computedLow < 0.0) {
        computedLow = 0.0;
    }
    // 兜底保证 step 有限且严格推进 low（low + step > low），避免极端浮点量级导致刻度循环停滞。
    const double boundScale = qMax(qAbs(computedLow), qAbs(computedHigh));
    const double ulp =
        std::nextafter(boundScale, std::numeric_limits<double>::infinity()) - boundScale;
    const double minStep = qMax(1e-10, qMax(boundScale * 1e-13, ulp * 4.0));
    if (!std::isfinite(computedStep) || !(computedStep > 0.0) || computedStep < minStep ||
        !(computedLow + computedStep > computedLow)) {
        computedStep = (std::isfinite(minStep) && minStep > 0.0) ? minStep : 1.0;
        computedLow = std::floor(low / computedStep) * computedStep;
        computedHigh = std::ceil(high / computedStep) * computedStep;
        if (!std::isfinite(computedLow)) {
            computedLow = low;
        }
        if (!std::isfinite(computedHigh)) {
            computedHigh = high;
        }
        if (nonNegative && computedLow < 0.0) {
            computedLow = 0.0;
        }
    }
    if (!(computedHigh > computedLow) || !(computedLow + computedStep > computedLow)) {
        computedHigh = computedLow + computedStep;
        if (!std::isfinite(computedHigh) || !(computedHigh > computedLow)) {
            computedLow = 0.0;
            computedHigh = 1.0;
            computedStep = 0.2;
        }
    }
    *step = computedStep;
    *outLow = computedLow;
    *outHigh = computedHigh;
}

QList<qint64> timeTicks(qint64 fromMs, qint64 toMs, qint64 minSpacingMs, qint64 *stepMs) {
    static const qint64 kSteps[] = {
        1000,           2000,           5000,           10000,           15000,
        30000,          60000,          120000,         300000,          600000,
        900000,         1800000,        3600000,        7200000,         10800000,
        21600000,       43200000,       kMsPerDay,      2 * kMsPerDay,   7 * kMsPerDay,
        14 * kMsPerDay, 30 * kMsPerDay, 91 * kMsPerDay, 182 * kMsPerDay, 365 * kMsPerDay};
    qint64 step = kSteps[sizeof(kSteps) / sizeof(kSteps[0]) - 1];
    for (size_t i = 0; i < sizeof(kSteps) / sizeof(kSteps[0]); ++i) {
        if (kSteps[i] >= minSpacingMs) {
            step = kSteps[i];
            break;
        }
    }
    *stepMs = step;
    QList<qint64> ticks;
    if (toMs <= fromMs) {
        return ticks;
    }
    // 按本机时间对齐：先换到本机时间的毫秒数再取整。
    const qint64 offset = QDateTime::fromMSecsSinceEpoch(fromMs).offsetFromUtc() * 1000LL;
    qint64 local = fromMs + offset;
    qint64 tick = (local / step) * step;
    if (tick < local) {
        tick += step;
    }
    for (; tick - offset <= toMs && ticks.size() < 1000; tick += step) {
        ticks << tick - offset;
    }
    return ticks;
}

QString tickLabel(qint64 timeMs, qint64 stepMs) {
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(timeMs);
    if (stepMs < 60000) {
        return time.toString(QStringLiteral("HH:mm:ss"));
    }
    if (stepMs < kMsPerDay) {
        return time.toString(QStringLiteral("HH:mm"));
    }
    return time.toString(QStringLiteral("MM-dd"));
}

}  // namespace trend
}  // namespace arp
