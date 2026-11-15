#include "arp/trend/curve_geometry.h"

#include <QDateTime>

#include <cmath>

namespace arp {
namespace trend {
namespace {

const qint64 kMsPerDay = 86400000;

bool good(const hisstore::HistoryPoint &point) { return hisstore::isGoodPoint(point); }

}  // namespace

QList<QList<QPointF> > curveRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                 qint64 toMs, LineStyle style) {
    QList<QList<QPointF> > runs;
    QList<QPointF> run;
    bool inRun = false;
    double lastValue = 0.0;
    // 区间开头的值：不晚于 fromMs 的最后一个点；之前没有点时从第一个点起。
    int first = 0;
    while (first + 1 < points.size() && points.at(first + 1).timeMs <= fromMs) {
        ++first;
    }
    for (int i = first; i < points.size(); ++i) {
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

QList<hisstore::TimeInterval> curveGaps(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                        qint64 toMs) {
    QList<hisstore::TimeInterval> gaps;
    hisstore::aggregatePoints(points, fromMs, toMs, &gaps);
    return gaps;
}

QList<qint64> energyResets(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                           qint64 toMs) {
    QList<qint64> resets;
    bool hasPrevious = false;
    double previous = 0.0;
    for (int i = 0; i < points.size(); ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (point.timeMs > toMs) {
            break;
        }
        if (!good(point)) {
            continue;
        }
        if (hasPrevious && point.timeMs > fromMs && point.value < previous) {
            resets << point.timeMs;
        }
        previous = point.value;
        hasPrevious = true;
    }
    return resets;
}

hisstore::HistoryPoint pointAt(const QList<hisstore::HistoryPoint> &points, qint64 timeMs,
                               bool *found) {
    *found = false;
    hisstore::HistoryPoint out;
    for (int i = 0; i < points.size() && points.at(i).timeMs <= timeMs; ++i) {
        out = points.at(i);
        *found = true;
    }
    return out;
}

QList<EnvelopeColumn> envelope(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                               qint64 toMs, int columns) {
    QList<EnvelopeColumn> out;
    if (columns <= 0 || toMs <= fromMs) {
        return out;
    }
    const double width = static_cast<double>(toMs - fromMs) / columns;
    for (int c = 0; c < columns; ++c) {
        EnvelopeColumn column;
        column.startMs = fromMs + static_cast<qint64>(width * c);
        column.endMs = c + 1 == columns ? toMs : fromMs + static_cast<qint64>(width * (c + 1));
        if (column.endMs > column.startMs) {
            const hisstore::HistoryAggregate aggregate =
                hisstore::aggregatePoints(points, column.startMs, column.endMs, nullptr);
            column.valid = aggregate.hasValue;
            column.minimum = aggregate.minValue;
            column.maximum = aggregate.maxValue;
            column.average = aggregate.avgValue;
        }
        out << column;
    }
    return out;
}

void niceRange(double low, double high, double *outLow, double *outHigh, double *step) {
    // 数据都不小于 0 时纵轴不往负数延（电量、功率这类从 0 起的量）。
    const bool nonNegative = low >= 0.0;
    if (!(high > low)) {
        const double pad = qAbs(low) > 1e-9 ? qAbs(low) * 0.1 : 1.0;
        low -= pad;
        high += pad;
    }
    const double margin = (high - low) * 0.05;
    low -= margin;
    high += margin;
    const double raw = (high - low) / 5.0;
    const double magnitude = std::pow(10.0, std::floor(std::log10(raw)));
    const double fraction = raw / magnitude;
    const double nice = fraction <= 1.0   ? 1.0
                        : fraction <= 2.0 ? 2.0
                        : fraction <= 5.0 ? 5.0
                                          : 10.0;
    *step = nice * magnitude;
    *outLow = std::floor(low / *step) * *step;
    *outHigh = std::ceil(high / *step) * *step;
    if (nonNegative && *outLow < 0.0) {
        *outLow = 0.0;
    }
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
