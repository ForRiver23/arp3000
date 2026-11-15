#include "arp/history/sample_data.h"

#include "arp/db/database.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/history/history_text.h"
#include "arp/history/sql_dialect.h"
#include "arp/scada/quality.h"

#include <QSet>

#include <algorithm>

namespace arp {
namespace history {
namespace {

const qint64 kMsPerMinute = 60000;
const qint64 kMsPerHour = 3600000;

/* 下一个对齐边界（本机时间）：分钟、整点、零点。 */
qint64 nextBoundary(qint64 ms, Granularity granularity) {
    const QDateTime time = QDateTime::fromMSecsSinceEpoch(ms);
    if (granularity == Granularity::Day) {
        return QDateTime(time.date().addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
    }
    const qint64 step = granularity == Granularity::Hour ? kMsPerHour : kMsPerMinute;
    const QDateTime floor =
        granularity == Granularity::Hour
            ? QDateTime(time.date(), QTime(time.time().hour(), 0))
            : QDateTime(time.date(), QTime(time.time().hour(), time.time().minute()));
    return floor.toMSecsSinceEpoch() + step;
}

bool goodPoint(const hisstore::HistoryPoint &point) { return hisstore::isGoodPoint(point); }

/* 段的取值。遥脉的累计是表底增量，遥测的累计是值对小时的积分。 */
SampleCell bucketCell(const PointSeries &series, qint64 start, qint64 end, BucketValue value) {
    SampleCell cell;
    QList<hisstore::TimeInterval> invalid;
    const hisstore::HistoryAggregate aggregate =
        hisstore::aggregatePoints(series.points, start, end, &invalid);
    if (!aggregate.hasValue) {
        cell.quality = HistoryText::tr("缺数");
        return cell;
    }
    cell.hasValue = true;
    switch (value) {
        case BucketValue::Average:
            cell.value = aggregate.avgValue;
            break;
        case BucketValue::Maximum:
            cell.value = aggregate.maxValue;
            break;
        case BucketValue::Minimum:
            cell.value = aggregate.minValue;
            break;
        case BucketValue::Last:
            cell.hasValue = aggregate.hasLast;
            cell.value = aggregate.lastValue;
            break;
        case BucketValue::Sum:
            if (series.registration.SIGTYPE == kSigTypePower) {
                int resets = 0;
                cell.value = energyIncrement(series.points, start, end, &resets);
            } else {
                cell.value =
                    aggregate.avgValue * static_cast<double>(aggregate.validMs) / kMsPerHour;
            }
            break;
    }
    cell.good = aggregate.invalidMs == 0;
    cell.quality = cell.good ? HistoryText::tr("正常") : HistoryText::tr("部分缺数");
    return cell;
}

}  // namespace

QString qualityText(qint64 quality, double value) {
    namespace q = scada::quality;
    if ((quality & q::Invalid) != 0) {
        return HistoryText::tr("无效");
    }
    if ((quality & q::NonTopical) != 0) {
        return HistoryText::tr("非当前值");
    }
    if ((quality & q::Blocked) != 0) {
        return HistoryText::tr("封锁");
    }
    if ((quality & q::Substituted) != 0) {
        return HistoryText::tr("置数");
    }
    if (value != value) {
        return HistoryText::tr("缺数");
    }
    return HistoryText::tr("正常");
}

QList<qint64> bucketStarts(qint64 fromMs, qint64 toMs, Granularity granularity) {
    QList<qint64> starts;
    if (granularity == Granularity::Raw) {
        return starts;
    }
    for (qint64 at = fromMs; at < toMs; at = nextBoundary(at, granularity)) {
        starts << at;
    }
    return starts;
}

QList<SampleRow> buildRows(const QList<PointSeries> &series, qint64 fromMs, qint64 toMs,
                           Granularity granularity, BucketValue value, int rowLimit,
                           bool *truncated) {
    QList<SampleRow> rows;
    if (truncated != nullptr) {
        *truncated = false;
    }
    if (granularity != Granularity::Raw) {
        const QList<qint64> starts = bucketStarts(fromMs, toMs, granularity);
        for (int b = 0; b < starts.size(); ++b) {
            if (rows.size() >= rowLimit) {
                if (truncated != nullptr) {
                    *truncated = true;
                }
                break;
            }
            const qint64 end = b + 1 < starts.size() ? starts.at(b + 1) : toMs;
            SampleRow row;
            row.timeMs = starts.at(b);
            for (int s = 0; s < series.size(); ++s) {
                row.cells << bucketCell(series.at(s), starts.at(b), end, value);
            }
            rows << row;
        }
        return rows;
    }
    // 原始：各点变化点时刻的并集，每个点沿用不晚于该时刻的最后一个点。
    QSet<qint64> timeSet;
    for (int s = 0; s < series.size(); ++s) {
        for (int p = 0; p < series.at(s).points.size(); ++p) {
            const qint64 at = series.at(s).points.at(p).timeMs;
            if (at >= fromMs && at < toMs) {
                timeSet.insert(at);
            }
        }
    }
    QList<qint64> times = timeSet.values();
    std::sort(times.begin(), times.end());
    QList<int> cursor;
    for (int s = 0; s < series.size(); ++s) {
        cursor << -1;
    }
    for (int t = 0; t < times.size(); ++t) {
        if (rows.size() >= rowLimit) {
            if (truncated != nullptr) {
                *truncated = true;
            }
            break;
        }
        SampleRow row;
        row.timeMs = times.at(t);
        for (int s = 0; s < series.size(); ++s) {
            const QList<hisstore::HistoryPoint> &points = series.at(s).points;
            int &at = cursor[s];
            while (at + 1 < points.size() && points.at(at + 1).timeMs <= row.timeMs) {
                ++at;
            }
            SampleCell cell;
            if (at < 0) {
                cell.quality = HistoryText::tr("缺数");
            } else {
                const hisstore::HistoryPoint &point = points.at(at);
                cell.hasValue = point.value == point.value;
                cell.value = point.value;
                cell.quality = qualityText(point.quality, point.value);
                cell.good = goodPoint(point);
                cell.held = point.timeMs != row.timeMs;
            }
            row.cells << cell;
        }
        rows << row;
    }
    return rows;
}

double energyIncrement(const QList<hisstore::HistoryPoint> &points, qint64 t1, qint64 t2,
                       int *resets) {
    double total = 0.0;
    bool hasPrevious = false;
    double previous = 0.0;
    for (int i = 0; i < points.size(); ++i) {
        const hisstore::HistoryPoint &point = points.at(i);
        if (point.timeMs > t2) {
            break;
        }
        if (!goodPoint(point)) {
            continue;
        }
        if (point.timeMs <= t1 || !hasPrevious) {
            previous = point.value;
            hasPrevious = true;
            continue;
        }
        const double step = point.value - previous;
        if (step >= 0.0) {
            total += step;
        } else if (resets != nullptr) {
            ++*resets;
        }
        previous = point.value;
    }
    return total;
}

PointStats computeStats(const PointSeries &series, qint64 fromMs, qint64 toMs) {
    PointStats stats;
    const hisstore::HistoryAggregate aggregate =
        hisstore::aggregatePoints(series.points, fromMs, toMs, nullptr);
    const qint64 span = aggregate.validMs + aggregate.invalidMs;
    stats.validRatio = span > 0 ? static_cast<double>(aggregate.validMs) / span : 0.0;
    if (!aggregate.hasValue) {
        return stats;
    }
    stats.hasValue = true;
    stats.maximum = aggregate.maxValue;
    stats.maximumMs = aggregate.maxTimeMs;
    stats.minimum = aggregate.minValue;
    stats.minimumMs = aggregate.minTimeMs;
    stats.weighted = aggregate.avgValue;
    double total = 0.0;
    int count = 0;
    for (int i = 0; i < series.points.size(); ++i) {
        const hisstore::HistoryPoint &point = series.points.at(i);
        if (point.timeMs >= fromMs && point.timeMs < toMs && goodPoint(point)) {
            total += point.value;
            ++count;
        }
    }
    stats.mean = count > 0 ? total / count : aggregate.avgValue;
    stats.hasSum = true;
    if (series.registration.SIGTYPE == kSigTypePower) {
        stats.sum = energyIncrement(series.points, fromMs, toMs, &stats.resets);
    } else {
        stats.sum = aggregate.avgValue * static_cast<double>(aggregate.validMs) / kMsPerHour;
    }
    return stats;
}

bool isUpperLimit(qint64 type) { return type == 1 || type == 3; }

bool isLowerLimit(qint64 type) { return type == 2 || type == 4; }

QString limitTypeText(qint64 type) {
    switch (type) {
        case 1:
            return HistoryText::tr("越上限");
        case 2:
            return HistoryText::tr("越下限");
        case 3:
            return HistoryText::tr("越上上限");
        case 4:
            return HistoryText::tr("越下下限");
        case 5:
            return HistoryText::tr("突变");
        default:
            break;
    }
    return HistoryText::tr("越限类型 %1").arg(type);
}

LimitSummary summarizeLimits(const QList<LimitRecord> &records, qint64 fromMs, qint64 toMs,
                             qint64 nowMs) {
    LimitSummary summary;
    for (int i = 0; i < records.size(); ++i) {
        const LimitRecord &record = records.at(i);
        const bool upper = isUpperLimit(record.BREAKLIMITTYPE);
        if ((!upper && !isLowerLimit(record.BREAKLIMITTYPE)) || !record.STARTTIME.isValid()) {
            continue;
        }
        LimitSpan span;
        span.type = record.BREAKLIMITTYPE;
        span.startMs = record.STARTTIME.toMSecsSinceEpoch();
        span.open = !record.ENDTIME.isValid() && record.RECOVERD == 0;
        span.endMs = record.ENDTIME.isValid() ? record.ENDTIME.toMSecsSinceEpoch()
                                              : (span.open ? qMin(toMs, nowMs) : span.startMs);
        const qint64 begin = qMax(span.startMs, fromMs);
        const qint64 end = qMin(span.endMs, toMs);
        const bool touches = span.startMs < toMs && (span.endMs > fromMs || span.startMs >= fromMs);
        if (!touches) {
            continue;
        }
        const qint64 overlap = qMax<qint64>(0, end - begin);
        if (upper) {
            ++summary.upperCount;
            summary.upperMs += overlap;
        } else {
            ++summary.lowerCount;
            summary.lowerMs += overlap;
        }
        summary.spans << span;
    }
    return summary;
}

bool loadLimitRecords(db::Database *db, qint64 sigType, qint64 signalId, const QDateTime &from,
                      const QDateTime &to, QList<LimitRecord> *out, QString *error) {
    const SqlDialect dialect(db->driver());
    const QString sql =
        QStringLiteral(
            "SELECT BREAKLIMITTYPE, STARTTIME, ENDTIME, RECOVERD FROM HTBREAKLIMITLOG "
            "WHERE SIGTYPE = ? AND SIGNALID = ? AND STARTTIME < %1 AND (ENDTIME IS NULL OR "
            "ENDTIME > %2) ORDER BY STARTTIME")
            .arg(dialect.dateSlot(), dialect.dateSlot());
    QList<DbRow> rows;
    const QList<DbParam> params =
        QList<DbParam>() << DbParam::integerParam(sigType) << DbParam::integerParam(signalId)
                         << SqlDialect::dateParam(to) << SqlDialect::dateParam(from);
    if (!db->queryRows(sql, params, &rows, error)) {
        return false;
    }
    out->clear();
    for (int i = 0; i < rows.size(); ++i) {
        const DbRow &row = rows.at(i);
        LimitRecord record;
        record.BREAKLIMITTYPE = SqlDialect::longOf(row.value(0));
        record.STARTTIME = SqlDialect::timeOf(row.value(1));
        record.ENDTIME = SqlDialect::timeOf(row.value(2));
        record.RECOVERD = SqlDialect::longOf(row.value(3));
        out->append(record);
    }
    return true;
}

QString durationText(qint64 ms) {
    const qint64 seconds = qMax<qint64>(0, ms / 1000);
    const QString clock = QStringLiteral("%1:%2:%3")
                              .arg((seconds / 3600) % 24, 2, 10, QLatin1Char('0'))
                              .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
                              .arg(seconds % 60, 2, 10, QLatin1Char('0'));
    if (seconds >= 86400) {
        return HistoryText::tr("%1 天 %2").arg(seconds / 86400).arg(clock);
    }
    return clock;
}

}  // namespace history
}  // namespace arp
