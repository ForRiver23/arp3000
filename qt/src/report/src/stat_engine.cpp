#include "stat_engine.h"

#include "arp/hisstore/history_aggregate.h"
#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/report/history_reader.h"
#include "arp/report/period.h"

#include <QDateTime>
#include <QObject>
#include <QStringList>

namespace arp {
namespace report {

namespace {

const qint64 kMsPerHour = 3600000;
const qint64 kMsPerMinute = 60000;

void keepFirstError(QString *firstError, const QString &error)
{
    if (firstError != nullptr && firstError->isEmpty() && !error.isEmpty()) {
        *firstError = error;
    }
}

void assignNumber(Cell *cell, double value)
{
    cell->hasRunValue = true;
    cell->runValue = value;
    cell->displayText = formatReportNumber(value, cell->decimalPlaces);
}

void assignTimestamp(Cell *cell, qint64 ms, const QString &format)
{
    cell->hasRunText = true;
    cell->displayText = QDateTime::fromMSecsSinceEpoch(ms).toString(format);
}

void assignMissing(Cell *cell, const QString &reason)
{
    cell->missing = true;
    cell->displayText = QString::fromLatin1(kMissingDisplay);
    cell->runMessage = reason;
}

QString formatMs(qint64 ms)
{
    return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString formatResets(const QList<hisstore::EnergyReset> &resets)
{
    if (resets.isEmpty()) {
        return QString();
    }
    QStringList parts;
    for (int i = 0; i < resets.size(); ++i) {
        const hisstore::EnergyReset &r = resets.at(i);
        parts << QObject::tr("%1（%2）到 %3（%4）")
                     .arg(formatMs(r.beforeMs), QString::number(r.beforeValue),
                          formatMs(r.afterMs), QString::number(r.afterValue));
    }
    return QObject::tr("表底回零或换表 %1 次，这几段不计入：%2。")
        .arg(resets.size())
        .arg(parts.join(QObject::tr("；")));
}

bool isValleyHour(int hourOfDay)
{
    return hourOfDay >= 0 && hourOfDay < 8;
}

bool isFlatHour(int hourOfDay)
{
    return (hourOfDay >= 8 && hourOfDay < 10) || (hourOfDay >= 12 && hourOfDay < 14)
           || (hourOfDay >= 15 && hourOfDay < 18) || (hourOfDay >= 21 && hourOfDay < 24);
}

} // namespace

StatEngine::StatEngine(HistoryReader *history, const Period &period, qint64 nowMs,
                                   int maxMinMode)
    : m_history(history)
    , m_period(period)
    , m_nowMs(nowMs)
    , m_maxMinMode(maxMinMode)
{
}

bool StatEngine::prefetchRange(int statType, qint64 offset, qint64 *fromMs, qint64 *toMs) const
{
    const qint64 startMs = m_period.start().toMSecsSinceEpoch();
    const qint64 endMs = m_period.end().toMSecsSinceEpoch();
    const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
    if (startMs > m_nowMs && offset >= 0) {
        return false;
    }
    if (statType == kStatDayAnalogHour || statType == kStatDayPowerHourMeter) {
        const qint64 atMs = startMs + offset * kMsPerHour + minOffMs;
        if ((offset >= 0 && atMs > endMs + minOffMs) || atMs > m_nowMs) {
            return false;
        }
        *fromMs = atMs;
        *toMs = atMs + 1;
        return true;
    }
    if (statTypeUsesMinutesOffset(statType)) {
        const qint64 atMs = startMs + offset * kMsPerMinute;
        if ((offset >= 0 && atMs > endMs) || atMs > m_nowMs) {
            return false;
        }
        *fromMs = atMs;
        *toMs = atMs + 1;
        return true;
    }
    if (statType == kStatDayPowerHourEnergy) {
        const qint64 slotStart = startMs + offset * kMsPerHour + minOffMs;
        if ((offset >= 0 && slotStart >= endMs + minOffMs) || slotStart >= m_nowMs) {
            return false;
        }
        *fromMs = slotStart;
        *toMs = qMin(slotStart + kMsPerHour, m_nowMs) + 1;
        return true;
    }
    *fromMs = qMin(startMs, startMs + minOffMs);
    *toMs = qMin(endMs + qMax<qint64>(0, minOffMs), m_nowMs) + 1;
    return *fromMs < *toMs;
}

void StatEngine::readInstantPoint(qint64 linkId, int storeMode, qint64 atMs, Cell *cell,
                                        QString *firstError)
{
    double val = 0.0;
    bool ok = false;
    QString error;
    if (!m_history->valueAt(linkId, storeMode, atMs, &val, &ok, &error)) {
        assignMissing(cell, error);
        keepFirstError(firstError, error);
        return;
    }
    if (!ok) {
        assignMissing(cell, QObject::tr("%1 没有可用数据。").arg(formatMs(atMs)));
        return;
    }
    assignNumber(cell, val);
}

StatEngine::DayAnalogStat StatEngine::computeDayAnalog(qint64 linkId, int storeMode,
                                                                   qint64 startMs, qint64 endMs,
                                                                   QString *firstError)
{
    DayAnalogStat stat;
    stat.dayStartMs = startMs;
    const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
    const qint64 shiftedStart = startMs + minOffMs;
    const qint64 cappedEnd = qMin(endMs + minOffMs, m_nowMs);
    if (cappedEnd <= shiftedStart) {
        return stat;
    }
    if (m_maxMinMode == kStatModeHourlyClock) {
        double sum = 0.0;
        int count = 0;
        for (qint64 t = shiftedStart; t < cappedEnd; t += kMsPerHour) {
            double val = 0.0;
            bool ok = false;
            QString error;
            if (!m_history->valueAt(linkId, storeMode, t, &val, &ok, &error)) {
                keepFirstError(firstError, error);
                continue;
            }
            if (!ok) {
                continue;
            }
            if (!stat.hasValue || val > stat.maxVal) {
                stat.maxVal = val;
                stat.maxTimeMs = t;
            }
            if (!stat.hasValue || val < stat.minVal) {
                stat.minVal = val;
                stat.minTimeMs = t;
            }
            stat.hasValue = true;
            sum += val;
            ++count;
        }
        if (count > 0) {
            stat.avgVal = sum / count;
            stat.weight = static_cast<double>(count);
        }
        return stat;
    }
    hisstore::HistoryAggregate agg;
    QString error;
    if (!m_history->aggregate(linkId, storeMode, shiftedStart, cappedEnd, &agg, &error)) {
        keepFirstError(firstError, error);
        return stat;
    }
    if (agg.hasValue) {
        stat.hasValue = true;
        stat.maxVal = agg.maxValue;
        stat.minVal = agg.minValue;
        stat.maxTimeMs = agg.maxTimeMs;
        stat.minTimeMs = agg.minTimeMs;
        stat.avgVal = agg.avgValue;
        stat.weight = agg.validMs > 0 ? static_cast<double>(agg.validMs) : 1.0;
    }
    return stat;
}

const QVector<StatEngine::DayAnalogStat> &StatEngine::monthDaysAnalog(qint64 linkId,
                                                                                  int storeMode,
                                                                                  QString *firstError)
{
    const Key key = qMakePair(linkId, storeMode);
    if (m_monthAnalogDaysCache.contains(key)) {
        return m_monthAnalogDaysCache[key];
    }
    QVector<DayAnalogStat> days;
    days.reserve(m_period.span());
    for (int d = 0; d < m_period.span(); ++d) {
        const qint64 s = m_period.slotStart(d).toMSecsSinceEpoch();
        const qint64 e = m_period.slotEnd(d).toMSecsSinceEpoch();
        days.append(computeDayAnalog(linkId, storeMode, s, e, firstError));
    }
    m_monthAnalogDaysCache.insert(key, days);
    return m_monthAnalogDaysCache[key];
}

StatEngine::PeriodAnalogStat StatEngine::aggregateAnalogList(
    const QVector<DayAnalogStat> &days) const
{
    PeriodAnalogStat out;
    double weightedSum = 0.0;
    double totalWeight = 0.0;
    for (int i = 0; i < days.size(); ++i) {
        const DayAnalogStat &d = days.at(i);
        if (!d.hasValue) {
            continue;
        }
        if (!out.hasValue || d.maxVal > out.maxVal) {
            out.maxVal = d.maxVal;
            out.maxTimeMs = d.maxTimeMs;
        }
        if (!out.hasValue || d.minVal < out.minVal) {
            out.minVal = d.minVal;
            out.minTimeMs = d.minTimeMs;
        }
        out.hasValue = true;
        const double w = d.weight > 0.0 ? d.weight : 1.0;
        weightedSum += d.avgVal * w;
        totalWeight += w;
    }
    if (totalWeight > 0.0) {
        out.avgVal = weightedSum / totalWeight;
        out.totalWeight = totalWeight;
    }
    return out;
}

const QVector<StatEngine::PeriodAnalogStat> &StatEngine::yearMonthsAnalog(qint64 linkId,
                                                                                      int storeMode,
                                                                                      QString *firstError)
{
    const Key key = qMakePair(linkId, storeMode);
    if (m_yearAnalogMonthsCache.contains(key)) {
        return m_yearAnalogMonthsCache[key];
    }
    QVector<PeriodAnalogStat> months;
    months.reserve(m_period.span());
    for (int m = 0; m < m_period.span(); ++m) {
        const QDateTime mStart = m_period.slotStart(m);
        const QDateTime mEnd = m_period.slotEnd(m);
        QVector<DayAnalogStat> days;
        for (QDate d = mStart.date(); d < mEnd.date(); d = d.addDays(1)) {
            const qint64 ds = QDateTime(d, QTime(0, 0)).toMSecsSinceEpoch();
            if (ds >= m_nowMs) {
                break;
            }
            const qint64 de = QDateTime(d.addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
            days.append(computeDayAnalog(linkId, storeMode, ds, de, firstError));
        }
        months.append(aggregateAnalogList(days));
    }
    m_yearAnalogMonthsCache.insert(key, months);
    return m_yearAnalogMonthsCache[key];
}

StatEngine::PeriodAnalogStat StatEngine::aggregateAnalogMonths(
    const QVector<PeriodAnalogStat> &months) const
{
    PeriodAnalogStat out;
    double weightedSum = 0.0;
    double totalWeight = 0.0;
    for (int i = 0; i < months.size(); ++i) {
        const PeriodAnalogStat &m = months.at(i);
        if (!m.hasValue) {
            continue;
        }
        if (!out.hasValue || m.maxVal > out.maxVal) {
            out.maxVal = m.maxVal;
            out.maxTimeMs = m.maxTimeMs;
        }
        if (!out.hasValue || m.minVal < out.minVal) {
            out.minVal = m.minVal;
            out.minTimeMs = m.minTimeMs;
        }
        out.hasValue = true;
        const double w = m.totalWeight > 0.0 ? m.totalWeight : 1.0;
        weightedSum += m.avgVal * w;
        totalWeight += w;
    }
    if (totalWeight > 0.0) {
        out.avgVal = weightedSum / totalWeight;
        out.totalWeight = totalWeight;
    }
    return out;
}

const QVector<double> &StatEngine::clockSamples(qint64 linkId, int storeMode, QString *firstError)
{
    const Key key = qMakePair(linkId, storeMode);
    if (m_clockSamplesCache.contains(key)) {
        return m_clockSamplesCache[key];
    }
    QVector<double> samples;
    const qint64 startMs = m_period.start().toMSecsSinceEpoch();
    const qint64 endMs = qMin(m_period.end().toMSecsSinceEpoch(), m_nowMs);
    const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
    /* 日报按 [BaseDate, EndDate] 含右端整点统计，月/年报按 < EndDate 整点统计。 */
    const bool inclusiveEnd = m_period.reportType() == kReportTypeDaily;
    for (qint64 t = startMs + minOffMs; inclusiveEnd ? (t <= endMs) : (t < endMs); t += kMsPerHour) {
        double val = 0.0;
        bool ok = false;
        QString error;
        if (!m_history->valueAt(linkId, storeMode, t, &val, &ok, &error)) {
            keepFirstError(firstError, error);
            continue;
        }
        if (ok) {
            samples.append(val);
        }
    }
    m_clockSamplesCache.insert(key, samples);
    return m_clockSamplesCache[key];
}

StatEngine::DayPowerStat StatEngine::computeDayPower(qint64 linkId, int storeMode,
                                                                 qint64 startMs, qint64 endMs,
                                                                 QString *firstError)
{
    DayPowerStat stat;
    stat.dayStartMs = startMs;
    const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
    const qint64 shiftedStart = startMs + minOffMs;
    const qint64 cappedEnd = qMin(endMs + minOffMs, m_nowMs);
    if (cappedEnd <= shiftedStart) {
        return stat;
    }
    double hourSum = 0.0;
    int hourCount = 0;
    QList<hisstore::EnergyReset> hourResets;
    int hourIndex = 0;
    for (qint64 t = shiftedStart; t < cappedEnd; t += kMsPerHour, ++hourIndex) {
        const qint64 tEnd = qMin(t + kMsPerHour, cappedEnd);
        double v0 = 0.0;
        double v1 = 0.0;
        bool ok0 = false;
        bool ok1 = false;
        QString error;
        if (!m_history->valueAt(linkId, storeMode, t, &v0, &ok0, &error)
            || !m_history->valueAt(linkId, storeMode, tEnd, &v1, &ok1, &error)) {
            keepFirstError(firstError, error);
            continue;
        }
        if (!ok0 || !ok1) {
            continue;
        }
        hisstore::EnergyDelta delta;
        if (!m_history->energyDelta(linkId, storeMode, t, tEnd, &delta, &error)) {
            keepFirstError(firstError, error);
            continue;
        }
        if (!stat.hasHourStat || delta.delta > stat.maxHourEnergy) {
            stat.maxHourEnergy = delta.delta;
            stat.maxHourMs = t;
        }
        if (!stat.hasHourStat || delta.delta < stat.minHourEnergy) {
            stat.minHourEnergy = delta.delta;
            stat.minHourMs = t;
        }
        stat.hasHourStat = true;
        hourSum += delta.delta;
        hourResets.append(delta.resets);
        ++hourCount;
        const int hourOfDay = QDateTime::fromMSecsSinceEpoch(t).time().hour();
        if (isValleyHour(hourOfDay)) {
            stat.hasValley = true;
            stat.valleyEnergy += delta.delta;
        } else if (isFlatHour(hourOfDay)) {
            stat.hasFlat = true;
            stat.flatEnergy += delta.delta;
        }
    }
    if (hourCount > 0) {
        stat.avgHourEnergy = hourSum / hourCount;
    }
    double firstVal = 0.0;
    double lastVal = 0.0;
    bool firstOk = false;
    bool lastOk = false;
    QString error;
    if (m_history->valueAt(linkId, storeMode, shiftedStart, &firstVal, &firstOk, &error)
        && m_history->valueAt(linkId, storeMode, cappedEnd, &lastVal, &lastOk, &error)
        && firstOk && lastOk) {
        hisstore::EnergyDelta total;
        if (m_history->energyDelta(linkId, storeMode, shiftedStart, cappedEnd, &total, &error)) {
            stat.hasSum = true;
            stat.sumEnergy = total.delta;
            stat.resets = total.resets;
        } else {
            keepFirstError(firstError, error);
        }
    } else {
        if (!error.isEmpty()) {
            keepFirstError(firstError, error);
        }
        // 当日 00:00 或日末单点表底缺测时，回退累加本日已有整点时段电量，避免单点缺测令整日电量作废。
        if (hourCount > 0) {
            stat.hasSum = true;
            stat.sumEnergy = hourSum;
            stat.resets = hourResets;
        }
    }
    return stat;
}

const QVector<StatEngine::DayPowerStat> &StatEngine::monthDaysPower(qint64 linkId,
                                                                                int storeMode,
                                                                                QString *firstError)
{
    const Key key = qMakePair(linkId, storeMode);
    if (m_monthPowerDaysCache.contains(key)) {
        return m_monthPowerDaysCache[key];
    }
    QVector<DayPowerStat> days;
    days.reserve(m_period.span());
    for (int d = 0; d < m_period.span(); ++d) {
        const qint64 s = m_period.slotStart(d).toMSecsSinceEpoch();
        const qint64 e = m_period.slotEnd(d).toMSecsSinceEpoch();
        days.append(computeDayPower(linkId, storeMode, s, e, firstError));
    }
    m_monthPowerDaysCache.insert(key, days);
    return m_monthPowerDaysCache[key];
}

StatEngine::PeriodPowerStat StatEngine::aggregatePowerDays(
    const QVector<DayPowerStat> &days) const
{
    PeriodPowerStat out;
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < days.size(); ++i) {
        const DayPowerStat &d = days.at(i);
        if (!d.hasSum) {
            continue;
        }
        if (!out.hasValue || d.sumEnergy > out.maxVal) {
            out.maxVal = d.sumEnergy;
            out.maxTimeMs = d.dayStartMs;
        }
        if (!out.hasValue || d.sumEnergy < out.minVal) {
            out.minVal = d.sumEnergy;
            out.minTimeMs = d.dayStartMs;
        }
        out.hasValue = true;
        sum += d.sumEnergy;
        out.resets.append(d.resets);
        ++count;
    }
    if (count > 0) {
        out.sumVal = sum;
        out.avgVal = sum / count;
    }
    return out;
}

const QVector<StatEngine::PeriodPowerStat> &StatEngine::yearMonthsPower(qint64 linkId,
                                                                                    int storeMode,
                                                                                    QString *firstError)
{
    const Key key = qMakePair(linkId, storeMode);
    if (m_yearPowerMonthsCache.contains(key)) {
        return m_yearPowerMonthsCache[key];
    }
    QVector<PeriodPowerStat> months;
    months.reserve(m_period.span());
    for (int m = 0; m < m_period.span(); ++m) {
        const QDateTime mStart = m_period.slotStart(m);
        const QDateTime mEnd = m_period.slotEnd(m);
        const qint64 ms0 = mStart.toMSecsSinceEpoch();
        const qint64 ms1 = qMin(mEnd.toMSecsSinceEpoch(), m_nowMs);
        PeriodPowerStat stat;
        if (ms1 > ms0) {
            double v0 = 0.0;
            double v1 = 0.0;
            bool ok0 = false;
            bool ok1 = false;
            QString error;
            if (m_history->valueAt(linkId, storeMode, ms0, &v0, &ok0, &error)
                && m_history->valueAt(linkId, storeMode, ms1, &v1, &ok1, &error) && ok0 && ok1) {
                hisstore::EnergyDelta total;
                if (m_history->energyDelta(linkId, storeMode, ms0, ms1, &total, &error)) {
                    stat.hasValue = true;
                    stat.sumVal = total.delta;
                    stat.maxTimeMs = ms0;
                    stat.minTimeMs = ms0;
                    stat.resets = total.resets;
                } else {
                    keepFirstError(firstError, error);
                }
            } else {
                if (!error.isEmpty()) {
                    keepFirstError(firstError, error);
                }
                /* 若月初/月末表底缺失，退回按当月有数据的日子累计。 */
                QVector<DayPowerStat> days;
                for (QDate d = mStart.date(); d < mEnd.date(); d = d.addDays(1)) {
                    const qint64 ds = QDateTime(d, QTime(0, 0)).toMSecsSinceEpoch();
                    if (ds >= m_nowMs) {
                        break;
                    }
                    days.append(computeDayPower(linkId, storeMode, ds,
                                                QDateTime(d.addDays(1), QTime(0, 0)).toMSecsSinceEpoch(),
                                                firstError));
                }
                stat = aggregatePowerDays(days);
                stat.maxTimeMs = ms0;
                stat.minTimeMs = ms0;
            }
        }
        months.append(stat);
    }
    m_yearPowerMonthsCache.insert(key, months);
    return m_yearPowerMonthsCache[key];
}

StatEngine::PeriodPowerStat StatEngine::aggregatePowerMonths(
    const QVector<PeriodPowerStat> &months) const
{
    PeriodPowerStat out;
    double sum = 0.0;
    int count = 0;
    for (int i = 0; i < months.size(); ++i) {
        const PeriodPowerStat &m = months.at(i);
        if (!m.hasValue) {
            continue;
        }
        if (!out.hasValue || m.sumVal > out.maxVal) {
            out.maxVal = m.sumVal;
            out.maxTimeMs = m.maxTimeMs;
        }
        if (!out.hasValue || m.sumVal < out.minVal) {
            out.minVal = m.sumVal;
            out.minTimeMs = m.minTimeMs;
        }
        out.hasValue = true;
        sum += m.sumVal;
        out.resets.append(m.resets);
        ++count;
    }
    if (count > 0) {
        out.sumVal = sum;
        out.avgVal = sum / count;
    }
    return out;
}

void StatEngine::evaluateRatio(qint64 linkId, int storeMode, int mode, Cell *cell,
                                     QString *firstError)
{
    if (m_period.start().toMSecsSinceEpoch() > m_nowMs) {
        return;
    }
    if ((mode == 0 && !cell->hasUpLimit && !cell->hasLowLimit)
        || (mode == 1 && !cell->hasUpLimit)
        || (mode == 2 && !cell->hasLowLimit)) {
        assignMissing(cell, QObject::tr("未配置合格率限值。"));
        return;
    }
    const QVector<double> &samples = clockSamples(linkId, storeMode, firstError);
    if (samples.isEmpty()) {
        assignMissing(cell, QObject::tr("周期内没有可用于合格率统计的整点数据。"));
        return;
    }
    int above = 0;
    int below = 0;
    for (int i = 0; i < samples.size(); ++i) {
        const double v = samples.at(i);
        if (cell->hasUpLimit && v > cell->upLimit) {
            ++above;
        } else if (cell->hasLowLimit && v < cell->lowLimit) {
            ++below;
        }
    }
    const int total = samples.size();
    const int ok = total - above - below;
    const double ratio = mode == 1 ? static_cast<double>(above) / total
                       : mode == 2 ? static_cast<double>(below) / total
                                   : static_cast<double>(ok) / total;
    assignNumber(cell, ratio);
}

void StatEngine::evaluateDayAnalog(qint64 linkId, int storeMode, int statType, qint64 offset,
                                         Cell *cell, QString *firstError)
{
    const qint64 startMs = m_period.start().toMSecsSinceEpoch();
    const qint64 endMs = m_period.end().toMSecsSinceEpoch();
    if (statType == kStatDayAnalogHour) {
        const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
        const qint64 atMs = startMs + offset * kMsPerHour + minOffMs;
        if ((offset >= 0 && atMs > endMs + minOffMs) || atMs > m_nowMs) {
            return;
        }
        readInstantPoint(linkId, storeMode, atMs, cell, firstError);
        return;
    }
    if (statType == kStatDayAnalog15Min) {
        const qint64 atMs = startMs + offset * kMsPerMinute;
        if ((offset >= 0 && atMs > endMs) || atMs > m_nowMs) {
            return;
        }
        readInstantPoint(linkId, storeMode, atMs, cell, firstError);
        return;
    }
    if (statType == kStatDayAnalogOkRatio || statType == kStatDayAnalogUpRatio
        || statType == kStatDayAnalogLowRatio) {
        const int mode = statType == kStatDayAnalogUpRatio ? 1 : (statType == kStatDayAnalogLowRatio ? 2 : 0);
        evaluateRatio(linkId, storeMode, mode, cell, firstError);
        return;
    }
    if (startMs >= m_nowMs) {
        return;
    }
    const Key key = qMakePair(linkId, storeMode);
    if (!m_dayAnalogCache.contains(key)) {
        m_dayAnalogCache.insert(key, computeDayAnalog(linkId, storeMode, startMs, endMs, firstError));
    }
    const DayAnalogStat &stat = m_dayAnalogCache[key];
    if (!stat.hasValue) {
        assignMissing(cell, QObject::tr("%1 起的时段内没有可用数据。").arg(formatMs(startMs)));
        return;
    }
    switch (statType) {
    case kStatDayAnalogMax: assignNumber(cell, stat.maxVal); break;
    case kStatDayAnalogMin: assignNumber(cell, stat.minVal); break;
    case kStatDayAnalogMaxTime: assignTimestamp(cell, stat.maxTimeMs, QStringLiteral("HH:mm:ss")); break;
    case kStatDayAnalogMinTime: assignTimestamp(cell, stat.minTimeMs, QStringLiteral("HH:mm:ss")); break;
    case kStatDayAnalogAvg: assignNumber(cell, stat.avgVal); break;
    default: assignMissing(cell, QObject::tr("不支持的统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluateMonthAnalog(qint64 linkId, int storeMode, int statType, qint64 offset,
                                           Cell *cell, QString *firstError)
{
    if (statType == kStatMonthAnalogOkRatio || statType == kStatMonthAnalogUpRatio
        || statType == kStatMonthAnalogLowRatio) {
        const int mode = statType == kStatMonthAnalogUpRatio ? 1
                       : (statType == kStatMonthAnalogLowRatio ? 2 : 0);
        evaluateRatio(linkId, storeMode, mode, cell, firstError);
        return;
    }
    if (m_period.start().toMSecsSinceEpoch() >= m_nowMs) {
        return;
    }
    const QVector<DayAnalogStat> &days = monthDaysAnalog(linkId, storeMode, firstError);
    if (statType >= kStatMonthAnalogDayMax && statType <= kStatMonthAnalogDayAvg) {
        if (offset < 0 || offset >= days.size()) {
            return;
        }
        const DayAnalogStat &d = days.at(static_cast<int>(offset));
        if (d.dayStartMs >= m_nowMs) {
            return;
        }
        if (!d.hasValue) {
            assignMissing(cell, QObject::tr("%1 没有可用数据。").arg(formatMs(d.dayStartMs)));
            return;
        }
        switch (statType) {
        case kStatMonthAnalogDayMax: assignNumber(cell, d.maxVal); break;
        case kStatMonthAnalogDayMin: assignNumber(cell, d.minVal); break;
        case kStatMonthAnalogDayMaxTime: assignTimestamp(cell, d.maxTimeMs, QStringLiteral("HH:mm:ss")); break;
        case kStatMonthAnalogDayMinTime: assignTimestamp(cell, d.minTimeMs, QStringLiteral("HH:mm:ss")); break;
        case kStatMonthAnalogDayAvg: assignNumber(cell, d.avgVal); break;
        default: break;
        }
        return;
    }
    const PeriodAnalogStat stat = aggregateAnalogList(days);
    if (!stat.hasValue) {
        assignMissing(cell, QObject::tr("本月没有可用数据。"));
        return;
    }
    switch (statType) {
    case kStatMonthAnalogMax: assignNumber(cell, stat.maxVal); break;
    case kStatMonthAnalogMin: assignNumber(cell, stat.minVal); break;
    case kStatMonthAnalogMaxTime:
        assignTimestamp(cell, stat.maxTimeMs, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        break;
    case kStatMonthAnalogMinTime:
        assignTimestamp(cell, stat.minTimeMs, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        break;
    case kStatMonthAnalogAvg: assignNumber(cell, stat.avgVal); break;
    default: assignMissing(cell, QObject::tr("不支持的统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluateYearAnalog(qint64 linkId, int storeMode, int statType, qint64 offset,
                                          Cell *cell, QString *firstError)
{
    if (statType == kStatYearAnalogOkRatio || statType == kStatYearAnalogUpRatio
        || statType == kStatYearAnalogLowRatio) {
        const int mode = statType == kStatYearAnalogUpRatio ? 1
                       : (statType == kStatYearAnalogLowRatio ? 2 : 0);
        evaluateRatio(linkId, storeMode, mode, cell, firstError);
        return;
    }
    if (m_period.start().toMSecsSinceEpoch() >= m_nowMs) {
        return;
    }
    const QVector<PeriodAnalogStat> &months = yearMonthsAnalog(linkId, storeMode, firstError);
    if (statType >= kStatYearAnalogMonthMax && statType <= kStatYearAnalogMonthAvg) {
        if (offset < 0 || offset >= months.size()) {
            return;
        }
        if (m_period.slotStart(offset).toMSecsSinceEpoch() >= m_nowMs) {
            return;
        }
        const PeriodAnalogStat &m = months.at(static_cast<int>(offset));
        if (!m.hasValue) {
            assignMissing(cell, QObject::tr("%1 月没有可用数据。").arg(offset + 1));
            return;
        }
        switch (statType) {
        case kStatYearAnalogMonthMax: assignNumber(cell, m.maxVal); break;
        case kStatYearAnalogMonthMin: assignNumber(cell, m.minVal); break;
        case kStatYearAnalogMonthMaxTime:
            assignTimestamp(cell, m.maxTimeMs, QStringLiteral("MM-dd HH:mm:ss"));
            break;
        case kStatYearAnalogMonthMinTime:
            assignTimestamp(cell, m.minTimeMs, QStringLiteral("MM-dd HH:mm:ss"));
            break;
        case kStatYearAnalogMonthAvg: assignNumber(cell, m.avgVal); break;
        default: break;
        }
        return;
    }
    const PeriodAnalogStat stat = aggregateAnalogMonths(months);
    if (!stat.hasValue) {
        assignMissing(cell, QObject::tr("本年没有可用数据。"));
        return;
    }
    switch (statType) {
    case kStatYearAnalogMax: assignNumber(cell, stat.maxVal); break;
    case kStatYearAnalogMaxTime:
        assignTimestamp(cell, stat.maxTimeMs, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        break;
    case kStatYearAnalogMin: assignNumber(cell, stat.minVal); break;
    case kStatYearAnalogMinTime:
        assignTimestamp(cell, stat.minTimeMs, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
        break;
    case kStatYearAnalogAvg: assignNumber(cell, stat.avgVal); break;
    default: assignMissing(cell, QObject::tr("不支持的统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluateDayPower(qint64 linkId, int storeMode, int statType, qint64 offset,
                                        Cell *cell, QString *firstError)
{
    const qint64 startMs = m_period.start().toMSecsSinceEpoch();
    const qint64 endMs = m_period.end().toMSecsSinceEpoch();
    const qint64 minOffMs = static_cast<qint64>(m_period.minutesOffset()) * kMsPerMinute;
    if (statType == kStatDayPowerHourMeter) {
        const qint64 atMs = startMs + offset * kMsPerHour + minOffMs;
        if ((offset >= 0 && atMs > endMs + minOffMs) || atMs > m_nowMs) {
            return;
        }
        readInstantPoint(linkId, storeMode, atMs, cell, firstError);
        return;
    }
    if (statType == kStatDayPower15MinMeter || statType == kStatDayPowerMinuteMeter) {
        const qint64 atMs = startMs + offset * kMsPerMinute;
        if ((offset >= 0 && atMs > endMs) || atMs > m_nowMs) {
            return;
        }
        readInstantPoint(linkId, storeMode, atMs, cell, firstError);
        return;
    }
    if (statType == kStatDayPowerHourEnergy) {
        const qint64 slotStart = startMs + offset * kMsPerHour + minOffMs;
        if ((offset >= 0 && slotStart >= endMs + minOffMs) || slotStart >= m_nowMs) {
            return;
        }
        const qint64 slotEnd = qMin(slotStart + kMsPerHour, m_nowMs);
        double v0 = 0.0;
        double v1 = 0.0;
        bool ok0 = false;
        bool ok1 = false;
        QString error;
        if (!m_history->valueAt(linkId, storeMode, slotStart, &v0, &ok0, &error)
            || !m_history->valueAt(linkId, storeMode, slotEnd, &v1, &ok1, &error)) {
            assignMissing(cell, error);
            keepFirstError(firstError, error);
            return;
        }
        if (!ok0 || !ok1) {
            assignMissing(cell, QObject::tr("%1 缺少可用表底。").arg(formatMs(ok0 ? slotEnd : slotStart)));
            return;
        }
        hisstore::EnergyDelta delta;
        if (!m_history->energyDelta(linkId, storeMode, slotStart, slotEnd, &delta, &error)) {
            assignMissing(cell, error);
            keepFirstError(firstError, error);
            return;
        }
        assignNumber(cell, delta.delta);
        if (!delta.resets.isEmpty()) {
            cell->runMessage = formatResets(delta.resets);
        }
        return;
    }
    if (startMs >= m_nowMs) {
        return;
    }
    const Key key = qMakePair(linkId, storeMode);
    if (!m_dayPowerCache.contains(key)) {
        m_dayPowerCache.insert(key, computeDayPower(linkId, storeMode, startMs, endMs, firstError));
    }
    const DayPowerStat &stat = m_dayPowerCache[key];
    if (statType == kStatDayPowerSum) {
        if (!stat.hasSum) {
            assignMissing(cell, QObject::tr("当日缺少起止表底，无法计算累计电度量。"));
            return;
        }
        assignNumber(cell, stat.sumEnergy);
        if (!stat.resets.isEmpty()) {
            cell->runMessage = formatResets(stat.resets);
        }
        return;
    }
    if (statType == kStatDayPowerValley) {
        if (!stat.hasValley) {
            assignMissing(cell, QObject::tr("当日没有谷时段电度量数据。"));
            return;
        }
        assignNumber(cell, stat.valleyEnergy);
        return;
    }
    if (statType == kStatDayPowerFlat) {
        if (!stat.hasFlat) {
            assignMissing(cell, QObject::tr("当日没有平时段电度量数据。"));
            return;
        }
        assignNumber(cell, stat.flatEnergy);
        return;
    }
    if (!stat.hasHourStat) {
        assignMissing(cell, QObject::tr("当日没有可用的整点时段电度量。"));
        return;
    }
    switch (statType) {
    case kStatDayPowerMaxHourEnergy: assignNumber(cell, stat.maxHourEnergy); break;
    case kStatDayPowerMinHourEnergy: assignNumber(cell, stat.minHourEnergy); break;
    case kStatDayPowerMaxHourTime: assignTimestamp(cell, stat.maxHourMs, QStringLiteral("HH:mm:ss")); break;
    case kStatDayPowerMinHourTime: assignTimestamp(cell, stat.minHourMs, QStringLiteral("HH:mm:ss")); break;
    case kStatDayPowerAvgHourEnergy: assignNumber(cell, stat.avgHourEnergy); break;
    default: assignMissing(cell, QObject::tr("不支持的电度统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluateMonthPower(qint64 linkId, int storeMode, int statType, qint64 offset,
                                          Cell *cell, QString *firstError)
{
    if (m_period.start().toMSecsSinceEpoch() >= m_nowMs) {
        return;
    }
    if (statType == kStatMonthPowerDayMeter) {
        if (offset < 0 || offset >= m_period.span()) {
            return;
        }
        const qint64 atMs = m_period.slotStart(offset).toMSecsSinceEpoch();
        if (atMs > m_nowMs) {
            return;
        }
        readInstantPoint(linkId, storeMode, atMs, cell, firstError);
        return;
    }
    const QVector<DayPowerStat> &days = monthDaysPower(linkId, storeMode, firstError);
    if (statType >= kStatMonthPowerDayMaxHour && statType <= kStatMonthPowerDaySum) {
        if (offset < 0 || offset >= days.size()) {
            return;
        }
        const DayPowerStat &d = days.at(static_cast<int>(offset));
        if (d.dayStartMs >= m_nowMs) {
            return;
        }
        if (statType == kStatMonthPowerDaySum) {
            if (!d.hasSum) {
                assignMissing(cell, QObject::tr("%1 缺少可用表底。").arg(formatMs(d.dayStartMs)));
                return;
            }
            assignNumber(cell, d.sumEnergy);
            if (!d.resets.isEmpty()) {
                cell->runMessage = formatResets(d.resets);
            }
            return;
        }
        if (!d.hasHourStat) {
            assignMissing(cell, QObject::tr("%1 没有可用的整点时段电度量。").arg(formatMs(d.dayStartMs)));
            return;
        }
        switch (statType) {
        case kStatMonthPowerDayMaxHour: assignNumber(cell, d.maxHourEnergy); break;
        case kStatMonthPowerDayMinHour: assignNumber(cell, d.minHourEnergy); break;
        case kStatMonthPowerDayMaxHourTime:
            assignTimestamp(cell, d.maxHourMs, QStringLiteral("HH:mm:ss"));
            break;
        case kStatMonthPowerDayMinHourTime:
            assignTimestamp(cell, d.minHourMs, QStringLiteral("HH:mm:ss"));
            break;
        case kStatMonthPowerDayAvgHour: assignNumber(cell, d.avgHourEnergy); break;
        default: break;
        }
        return;
    }
    const PeriodPowerStat stat = aggregatePowerDays(days);
    if (!stat.hasValue) {
        assignMissing(cell, QObject::tr("本月没有可用的电度统计数据。"));
        return;
    }
    switch (statType) {
    case kStatMonthPowerMaxDay: assignNumber(cell, stat.maxVal); break;
    case kStatMonthPowerMinDay: assignNumber(cell, stat.minVal); break;
    case kStatMonthPowerMaxDayDate: assignTimestamp(cell, stat.maxTimeMs, QStringLiteral("yyyy-MM-dd")); break;
    case kStatMonthPowerMinDayDate: assignTimestamp(cell, stat.minTimeMs, QStringLiteral("yyyy-MM-dd")); break;
    case kStatMonthPowerAvgDay: assignNumber(cell, stat.avgVal); break;
    case kStatMonthPowerSum:
        assignNumber(cell, stat.sumVal);
        if (!stat.resets.isEmpty()) {
            cell->runMessage = formatResets(stat.resets);
        }
        break;
    default: assignMissing(cell, QObject::tr("不支持的电度统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluateYearPower(qint64 linkId, int storeMode, int statType, qint64 offset,
                                         Cell *cell, QString *firstError)
{
    if (m_period.start().toMSecsSinceEpoch() >= m_nowMs) {
        return;
    }
    const QVector<PeriodPowerStat> &months = yearMonthsPower(linkId, storeMode, firstError);
    if (statType == kStatYearPowerMonthSum) {
        if (offset < 0 || offset >= months.size()) {
            return;
        }
        if (m_period.slotStart(offset).toMSecsSinceEpoch() >= m_nowMs) {
            return;
        }
        const PeriodPowerStat &m = months.at(static_cast<int>(offset));
        if (!m.hasValue) {
            assignMissing(cell, QObject::tr("%1 月没有可用的电度数据。").arg(offset + 1));
            return;
        }
        assignNumber(cell, m.sumVal);
        if (!m.resets.isEmpty()) {
            cell->runMessage = formatResets(m.resets);
        }
        return;
    }
    const PeriodPowerStat stat = aggregatePowerMonths(months);
    if (!stat.hasValue) {
        assignMissing(cell, QObject::tr("本年没有可用的电度统计数据。"));
        return;
    }
    switch (statType) {
    case kStatYearPowerMaxMonth: assignNumber(cell, stat.maxVal); break;
    case kStatYearPowerMinMonth: assignNumber(cell, stat.minVal); break;
    case kStatYearPowerMaxMonthDate: assignTimestamp(cell, stat.maxTimeMs, QStringLiteral("yyyy-MM")); break;
    case kStatYearPowerMinMonthDate: assignTimestamp(cell, stat.minTimeMs, QStringLiteral("yyyy-MM")); break;
    case kStatYearPowerAvgMonth: assignNumber(cell, stat.avgVal); break;
    case kStatYearPowerSum:
        assignNumber(cell, stat.sumVal);
        if (!stat.resets.isEmpty()) {
            cell->runMessage = formatResets(stat.resets);
        }
        break;
    default: assignMissing(cell, QObject::tr("不支持的电度统计码 %1。").arg(statType)); break;
    }
}

void StatEngine::evaluate(qint64 linkId, int storeMode, int statType, qint64 offset,
                                Cell *cell, QString *firstError)
{
    const int cls = statType & kStatClassMask;
    const int periodBits = statType & kStatPeriodMask;
    if (cls == kStatClassAnalog) {
        if (periodBits == kStatPeriodDay) {
            evaluateDayAnalog(linkId, storeMode, statType, offset, cell, firstError);
        } else if (periodBits == kStatPeriodMonth) {
            evaluateMonthAnalog(linkId, storeMode, statType, offset, cell, firstError);
        } else if (periodBits == kStatPeriodYear) {
            evaluateYearAnalog(linkId, storeMode, statType, offset, cell, firstError);
        } else {
            assignMissing(cell, QObject::tr("不认识的统计码 %1。").arg(statType));
        }
        return;
    }
    if (cls == kStatClassPower) {
        if (periodBits == kStatPeriodDay) {
            evaluateDayPower(linkId, storeMode, statType, offset, cell, firstError);
        } else if (periodBits == kStatPeriodMonth) {
            evaluateMonthPower(linkId, storeMode, statType, offset, cell, firstError);
        } else if (periodBits == kStatPeriodYear) {
            evaluateYearPower(linkId, storeMode, statType, offset, cell, firstError);
        } else {
            assignMissing(cell, QObject::tr("不认识的统计码 %1。").arg(statType));
        }
        return;
    }
    assignMissing(cell, QObject::tr("不认识的统计码 %1。").arg(statType));
}

} // namespace report
} // namespace arp
