#include "segment_row.h"

#include "arp/hisstore/curve_codec.h"
#include "arp/hisstore/day_record.h"
#include "arp/hisstore/store_units.h"

#include "arp/scada/quality.h"

#include <QList>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerMinute = 60000;
const qint64 kMsPerDay = 86400000;

void setError(QString *error, const QString &text) {
    if (error != nullptr) {
        *error = text;
    }
}

bool isValidMinutePeriodMs(qint64 periodMs) {
    return periodMs >= kMsPerMinute && periodMs <= kMsPerDay
           && periodMs % kMsPerMinute == 0
           && (DayRecord::kMinutesPerDay % (periodMs / kMsPerMinute) == 0);
}

/* 每个整点取该点内最后一个有效时段的值，没有则 NaN。 */
QList<double> hourlyLast(const QList<double> &slotValues, int periodMinutes) {
    QList<double> hourly;
    for (int h = 0; h < 24; ++h) {
        hourly.append(CurveCodec::missingValue());
    }
    if (periodMinutes <= 0) {
        return hourly;
    }
    for (int i = 0; i < slotValues.size(); ++i) {
        if (!CurveCodec::isMissing(slotValues.at(i))) {
            const int hour = (i * periodMinutes) / 60;
            if (hour >= 0 && hour < hourly.size()) {
                hourly[hour] = slotValues.at(i);
            }
        }
    }
    return hourly;
}

/* 整点增量：本点读数减去前一点读数，两者都有效才有值；第 0 点没有前值，为 NaN。 */
QList<double> hourlyIncrements(const QList<double> &readings) {
    QList<double> increments;
    for (int h = 0; h < readings.size(); ++h) {
        if (h == 0 || CurveCodec::isMissing(readings.at(h)) || CurveCodec::isMissing(readings.at(h - 1))) {
            increments.append(CurveCodec::missingValue());
        } else {
            increments.append(readings.at(h) - readings.at(h - 1));
        }
    }
    return increments;
}

/* 段的 CURVEVALUE 解出时段数组：版本 1，缺数为 NaN；空 BLOB 视作空段，非空但损坏或时段数不整除一天时返回假。 */
bool decodeMinutePoints(const QByteArray &blob, qint64 startMs, QList<HistoryPoint> *points,
                        qint64 *periodMs) {
    points->clear();
    *periodMs = 0;
    if (blob.isEmpty()) {
        return true;
    }
    QList<double> slotValues;
    if (!CurveCodec::decode(blob, &slotValues) || slotValues.isEmpty()) {
        return false;
    }
    const qint64 candidatePeriod = kMsPerDay / slotValues.size();
    if (kMsPerDay % slotValues.size() != 0 || !isValidMinutePeriodMs(candidatePeriod)) {
        return false;
    }
    *periodMs = candidatePeriod;
    points->reserve(slotValues.size());
    for (int i = 0; i < slotValues.size(); ++i) {
        const qint64 at = startMs + static_cast<qint64>(i) * (*periodMs);
        if (CurveCodec::isMissing(slotValues.at(i))) {
            points->append(HistoryPoint(at, CurveCodec::missingValue(), scada::quality::Invalid));
        } else {
            points->append(HistoryPoint(at, slotValues.at(i), 0));
        }
    }
    return true;
}

} // namespace

SegmentRow::SegmentRow()
    : LINKID(0)
    , YMD(0)
    , hasStats(false)
    , MAXVALUE(0)
    , MINVALUE(0)
    , MAXTIME(0)
    , MINTIME(0)
    , AVGVALUE(0)
    , SUMVALUE(0)
    , hasClock(false)
    , hasMeter(false)
    , hasCurve(false)
{
}

bool rowFromSegment(const Segment &segment, SegmentRow *row, QString *error) {
    *row = SegmentRow();
    row->LINKID = segment.linkId;
    row->YMD = segment.startMs;
    if (segment.storeMode == kStoreMinute) {
        if (!isValidMinutePeriodMs(segment.periodMs)) {
            setError(error, QStringLiteral("分钟级段的时段长度不合法: %1").arg(segment.periodMs));
            return false;
        }
        const int periodMinutes = static_cast<int>(segment.periodMs / kMsPerMinute);
        DayRecord day(segment.startMs, periodMinutes);
        if (day.slotCount() <= 0) {
            setError(error, QStringLiteral("分钟级段的时段长度不合法: %1").arg(segment.periodMs));
            return false;
        }
        QList<double> slotValues;
        for (int i = 0; i < day.slotCount(); ++i) {
            slotValues.append(CurveCodec::missingValue());
        }
        for (int i = 0; i < segment.points.size(); ++i) {
            const HistoryPoint &point = segment.points.at(i);
            const qint64 offset = point.timeMs - segment.startMs;
            if (offset < 0 || offset % segment.periodMs != 0) {
                continue;
            }
            const qint64 index = offset / segment.periodMs;
            if (index < slotValues.size() && isGoodPoint(point)) {
                slotValues[static_cast<int>(index)] = point.value;
            }
        }
        if (!day.restoreSlots(slotValues)) {
            setError(error, QStringLiteral("分钟级段的时段数不对"));
            return false;
        }
        row->hasCurve = true;
        row->CURVEVALUE = day.curveBlob();
        row->hasClock = true;
        if (segment.energy) {
            const QList<double> readings = hourlyLast(slotValues, periodMinutes);
            row->CLOCKVALUE = CurveCodec::encode(hourlyIncrements(readings));
            row->hasMeter = true;
            row->CLOCKMETER = CurveCodec::encode(readings);
        } else {
            row->CLOCKVALUE = day.clockBlob();
        }
    } else {
        const QByteArray blob = CurveCodec::encodeChanges(segment.points, segment.startMs);
        if (blob.isEmpty()) {
            setError(error, QStringLiteral("秒级段有变化点超出一小时范围"));
            return false;
        }
        row->hasCurve = true;
        row->CURVEVALUE = blob;
    }
    const DayStats &stats = segment.stats;
    row->hasStats = stats.hasValue;
    row->MAXVALUE = stats.maxValue;
    row->MINVALUE = stats.minValue;
    row->MAXTIME = stats.maxTimeMs;
    row->MINTIME = stats.minTimeMs;
    row->AVGVALUE = stats.avgValue;
    row->SUMVALUE = stats.sumValue;
    return true;
}

bool segmentFromRow(const SegmentRow &row, int storeMode, Segment *segment, QString *error) {
    segment->linkId = row.LINKID;
    segment->storeMode = storeMode;
    segment->startMs = row.YMD;
    if (row.hasStats) {
        segment->stats.hasValue = true;
        segment->stats.maxValue = row.MAXVALUE;
        segment->stats.minValue = row.MINVALUE;
        segment->stats.maxTimeMs = row.MAXTIME;
        segment->stats.minTimeMs = row.MINTIME;
        segment->stats.avgValue = row.AVGVALUE;
        segment->stats.sumValue = row.SUMVALUE;
    }
    if (storeMode == kStoreMinute) {
        if (row.hasCurve
            && !decodeMinutePoints(row.CURVEVALUE, segment->startMs, &segment->points,
                                   &segment->periodMs)) {
            setError(error, QStringLiteral("分钟级段的曲线格式不合法（段起点 %1）").arg(row.YMD));
            return false;
        }
    } else if (row.hasCurve
               && !CurveCodec::decodeChanges(row.CURVEVALUE, segment->startMs, &segment->points)) {
        setError(error, QStringLiteral("秒级段的曲线不是版本 2 的格式（段起点 %1）").arg(row.YMD));
        return false;
    }
    return true;
}

} // namespace hisstore
} // namespace arp
