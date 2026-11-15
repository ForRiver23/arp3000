#include "arp/history/sample_data.h"

#include "arp/db/database.h"
#include "arp/hisstore/history_query.h"
#include "arp/history/history_text.h"
#include "arp/history/sql_dialect.h"
#include "arp/scada/quality.h"

#include <QSet>
#include <QVector>

#include <algorithm>

namespace arp {
namespace history {
namespace {

bool goodPoint(const hisstore::HistoryPoint &point) { return hisstore::isGoodPoint(point); }

hisstore::BucketWidth widthOf(Granularity granularity) {
    return granularity == Granularity::Day    ? hisstore::BucketWidth::Day
           : granularity == Granularity::Hour ? hisstore::BucketWidth::Hour
                                              : hisstore::BucketWidth::Minute;
}

bool isMeter(const HTDAYSTORE &registration) { return registration.SIGTYPE == kSigTypePower; }

/* 分钟、小时、日粒度的行：hisstore 逐桶交来的格子按桶号放进行里，超过行数上限的桶只计入统计。 */
class RowSink : public hisstore::BucketSink {
public:
    RowSink(QList<SampleRow> *rows, const QList<HTDAYSTORE> &points, BucketValue value,
            const std::function<bool()> &cancelled)
        : m_rows(rows), m_points(points), m_value(value), m_cancelled(cancelled) {}

    bool onBucket(int keyIndex, int bucketIndex, const hisstore::BucketStats &bucket) override {
        if (bucketIndex < m_rows->size()) {
            (*m_rows)[bucketIndex].cells[keyIndex] =
                bucketCell(bucket, m_value, isMeter(m_points.at(keyIndex)));
        }
        return !m_cancelled || !m_cancelled();
    }

private:
    QList<SampleRow> *m_rows;
    QList<HTDAYSTORE> m_points;
    BucketValue m_value;
    std::function<bool()> m_cancelled;
};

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
    if (granularity == Granularity::Raw) {
        return QList<qint64>();
    }
    return hisstore::bucketStarts(fromMs, toMs, widthOf(granularity));
}

SampleCell bucketCell(const hisstore::BucketStats &bucket, BucketValue value, bool meter) {
    SampleCell cell;
    if (!bucket.aggregate.hasValue) {
        cell.quality = HistoryText::tr("缺数");
        return cell;
    }
    hisstore::BucketValue which = hisstore::BucketValue::Weighted;
    switch (value) {
        case BucketValue::Average:
            break;
        case BucketValue::Maximum:
            which = hisstore::BucketValue::Maximum;
            break;
        case BucketValue::Minimum:
            which = hisstore::BucketValue::Minimum;
            break;
        case BucketValue::Last:
            which = hisstore::BucketValue::Last;
            break;
        case BucketValue::Sum:
            which = hisstore::BucketValue::Sum;
            break;
    }
    cell.hasValue = bucket.value(which, meter, &cell.value);
    cell.good = bucket.aggregate.invalidMs == 0;
    cell.quality = cell.good ? HistoryText::tr("正常") : HistoryText::tr("部分缺数");
    return cell;
}

QList<SampleRow> buildRows(const QList<PointSeries> &series, qint64 fromMs, qint64 toMs,
                           Granularity granularity, BucketValue value, int rowLimit,
                           bool *truncated) {
    QList<SampleRow> rows;
    if (truncated != nullptr) {
        *truncated = false;
    }
    if (granularity != Granularity::Raw) {
        // 内存里的点一遍分桶（hisstore 的 aggregateBuckets），不每段从头扫。
        const QList<qint64> starts = bucketStarts(fromMs, toMs, granularity);
        const int count = qMin(starts.size(), rowLimit);
        if (truncated != nullptr) {
            *truncated = starts.size() > rowLimit;
        }
        for (int b = 0; b < count; ++b) {
            SampleRow row;
            row.timeMs = starts.at(b);
            rows << row;
        }
        for (int s = 0; s < series.size(); ++s) {
            const QVector<hisstore::BucketStats> buckets =
                hisstore::aggregateBuckets(series.at(s).points, starts, toMs, nullptr);
            for (int b = 0; b < count && b < buckets.size(); ++b) {
                rows[b].cells << bucketCell(buckets.at(b), value,
                                            isMeter(series.at(s).registration));
            }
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

PointStats computeStats(const PointSeries &series, qint64 fromMs, qint64 toMs) {
    hisstore::BucketStats total;
    if (toMs > fromMs) {
        hisstore::aggregateBuckets(series.points, QList<qint64>() << fromMs, toMs, &total);
    }
    return statsOf(total, isMeter(series.registration));
}

PointStats statsOf(const hisstore::BucketStats &total, bool meter) {
    PointStats stats;
    stats.validRatio = total.validRatio();
    if (!total.aggregate.hasValue) {
        return stats;
    }
    stats.hasValue = true;
    stats.maximum = total.aggregate.maxValue;
    stats.maximumMs = total.aggregate.maxTimeMs;
    stats.minimum = total.aggregate.minValue;
    stats.minimumMs = total.aggregate.minTimeMs;
    stats.weighted = total.aggregate.avgValue;
    stats.mean = total.mean();
    stats.hasSum = true;
    stats.sum = meter ? total.energy.delta : total.integral;
    stats.resets = meter ? total.energy.resets.size() : 0;
    return stats;
}

bool querySamples(hisstore::HistoryQuery *query, const QList<HTDAYSTORE> &points, qint64 fromMs,
                  qint64 toMs, Granularity granularity, BucketValue value, int rowLimit,
                  SampleResult *out, QString *error, const std::function<bool()> &cancelled) {
    *out = SampleResult();
    QList<hisstore::SeriesKey> keys;
    for (int i = 0; i < points.size(); ++i) {
        keys << hisstore::SeriesKey(points.at(i).ID, static_cast<int>(points.at(i).STOREMODE));
    }
    if (granularity == Granularity::Raw) {
        // 勾选的点一次读（hisstore 的多登记读）。
        QList<QList<hisstore::HistoryPoint> > raw;
        if (!query->rawRanges(keys, fromMs, toMs, &raw, error)) {
            return false;
        }
        QList<PointSeries> series;
        for (int i = 0; i < points.size(); ++i) {
            PointSeries item;
            item.registration = points.at(i);
            item.points = raw.at(i);
            series << item;
            out->stats << computeStats(item, fromMs, toMs);
        }
        out->rows = buildRows(series, fromMs, toMs, granularity, value, rowLimit, &out->truncated);
        return true;
    }
    const QList<qint64> starts = bucketStarts(fromMs, toMs, granularity);
    out->truncated = starts.size() > rowLimit;
    for (int b = 0; b < starts.size() && b < rowLimit; ++b) {
        SampleRow row;
        row.timeMs = starts.at(b);
        for (int i = 0; i < points.size(); ++i) {
            row.cells << SampleCell();
        }
        out->rows << row;
    }
    RowSink sink(&out->rows, points, value, cancelled);
    QList<hisstore::BucketStats> totals;
    if (!query->buckets(keys, starts, toMs, &sink, &totals, error)) {
        out->rows.clear();
        return false;
    }
    for (int i = 0; i < points.size(); ++i) {
        out->stats << statsOf(totals.at(i), isMeter(points.at(i)));
    }
    return true;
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
