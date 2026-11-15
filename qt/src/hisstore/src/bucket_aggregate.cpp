#include "arp/hisstore/bucket_aggregate.h"

#include <QDate>
#include <QDateTime>
#include <QTime>

#include <cstring>

namespace arp {
namespace hisstore {

namespace {

const qint64 kMsPerMinute = 60000;
const qint64 kMsPerHour = 3600000;

/* 两个点的状态相同：品质相同，值按位相同（NaN 与 NaN 相同）。与 rawRange 判断变化点的规则一致。 */
bool sameState(const HistoryPoint &a, const HistoryPoint &b) {
    const bool sameValue = (qIsNaN(a.value) && qIsNaN(b.value))
                           || std::memcmp(&a.value, &b.value, sizeof(double)) == 0;
    return a.quality == b.quality && sameValue;
}

qint64 stepOf(BucketWidth width) {
    return width == BucketWidth::Hour ? kMsPerHour : kMsPerMinute;
}

/*
 * 有时差切换的那天，[fromMs, limit) 里的分钟或整点边界：逐分钟看本机时间（各地时差都是整分钟，
 * 本机的分钟边界就是 UTC 的分钟边界），整点要本机时间的分钟为 0。半小时的夏令时（本机时间退回
 * 半小时、同一个整点出现在 1.5 小时之后）也对；一年只有一两天走这里，逐分钟换算不慢。
 */
void boundariesOnShiftDay(qint64 dayStart, qint64 fromMs, qint64 limit, BucketWidth width,
                          QList<qint64> *starts) {
    const qint64 first = dayStart > fromMs ? dayStart : fromMs;
    for (qint64 at = dayStart + ((first - dayStart) / kMsPerMinute + 1) * kMsPerMinute;
         at < limit; at += kMsPerMinute) {
        if (width == BucketWidth::Minute
            || QDateTime::fromMSecsSinceEpoch(at).time().minute() == 0) {
            *starts << at;
        }
    }
}

} // namespace

QList<qint64> bucketStarts(qint64 fromMs, qint64 toMs, BucketWidth width) {
    QList<qint64> starts;
    if (toMs <= fromMs) {
        return starts;
    }
    starts << fromMs;
    /* 按本机的日子走：一天里时差不变时，分钟、整点边界就是零点加整数倍步长，不必逐个换算本机时间
     * （一年的分钟桶有五十多万个）；有时差切换的那天逐分钟换算。 */
    for (QDate day = QDateTime::fromMSecsSinceEpoch(fromMs).date();; day = day.addDays(1)) {
        const qint64 dayStart = QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch();
        if (dayStart >= toMs) {
            break;
        }
        const qint64 dayEnd = QDateTime(day.addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
        if (dayStart > fromMs) {
            starts << dayStart;
        }
        if (width == BucketWidth::Day) {
            continue;
        }
        const qint64 limit = qMin(dayEnd, toMs);
        const bool steady = QDateTime::fromMSecsSinceEpoch(dayStart).offsetFromUtc()
                            == QDateTime::fromMSecsSinceEpoch(dayEnd - 1).offsetFromUtc();
        if (steady) {
            const qint64 step = stepOf(width);
            const qint64 first = dayStart > fromMs ? dayStart : fromMs;
            for (qint64 at = dayStart + ((first - dayStart) / step + 1) * step; at < limit;
                 at += step) {
                starts << at;
            }
        } else {
            boundariesOnShiftDay(dayStart, fromMs, limit, width, &starts);
        }
    }
    return starts;
}

BucketStats::BucketStats()
    : startMs(0)
    , endMs(0)
    , sampleCount(0)
    , sampleSum(0.0)
    , integral(0.0)
{
}

double BucketStats::mean() const {
    return sampleCount > 0 ? sampleSum / sampleCount : aggregate.avgValue;
}

double BucketStats::validRatio() const {
    const qint64 span = aggregate.validMs + aggregate.invalidMs;
    return span > 0 ? static_cast<double>(aggregate.validMs) / static_cast<double>(span) : 0.0;
}

bool BucketStats::value(BucketValue which, bool meter, double *out) const {
    switch (which) {
    case BucketValue::Average:
        *out = mean();
        break;
    case BucketValue::Maximum:
        *out = aggregate.maxValue;
        break;
    case BucketValue::Minimum:
        *out = aggregate.minValue;
        break;
    case BucketValue::Last:
        *out = aggregate.lastValue;
        return aggregate.hasValue && aggregate.hasLast;
    case BucketValue::Sum:
        *out = meter ? energy.delta : integral;
        break;
    case BucketValue::Weighted:
        *out = aggregate.avgValue;
        break;
    case BucketValue::ValidRatio:
        *out = validRatio();
        return true;
    }
    return aggregate.hasValue;
}

BucketSink::~BucketSink() {
}

BucketAggregator::BucketAggregator(const QList<qint64> &starts, qint64 toMs, BucketSink *sink,
                                   const QList<int> &keyIndexes)
    : m_starts(starts.toVector())
    , m_toMs(toMs)
    , m_sink(sink)
    , m_keyIndexes(keyIndexes.isEmpty() ? QList<int>() << 0 : keyIndexes)
    , m_index(-1)
    , m_cursor(starts.isEmpty() ? toMs : starts.first())
    , m_hasState(false)
    , m_hasLastGood(false)
    , m_finished(starts.isEmpty() || toMs <= starts.last())
    , m_stopped(false)
    , m_totalStarted(false)
    , m_bucketEnergy(0, 0)
    , m_totalEnergy(m_cursor, toMs)
{
    m_bucket.weighted = 0.0;
    m_total.weighted = 0.0;
    m_total.stats.startMs = m_cursor;
    m_total.stats.endMs = toMs;
}

qint64 BucketAggregator::endOf(int index) const {
    return index + 1 < m_starts.size() ? m_starts.at(index + 1) : m_toMs;
}

void BucketAggregator::foldInterval(Fold *fold, qint64 start, qint64 end) const {
    /* 与 aggregatePoints 的累加逐项相同，所以时间加权部分按位一致。 */
    const qint64 duration = end - start;
    const bool good = m_hasState && isGoodPoint(m_state);
    HistoryAggregate &aggregate = fold->stats.aggregate;
    if (start == fold->stats.startMs) {
        aggregate.hasFirst = good;
        aggregate.firstValue = m_state.value;
    }
    aggregate.hasLast = good;
    aggregate.lastValue = m_state.value;
    if (!good) {
        aggregate.invalidMs += duration;
        return;
    }
    aggregate.validMs += duration;
    fold->weighted += m_state.value * static_cast<double>(duration);
    if (!aggregate.hasValue || m_state.value > aggregate.maxValue) {
        aggregate.maxValue = m_state.value;
        aggregate.maxTimeMs = start;
    }
    if (!aggregate.hasValue || m_state.value < aggregate.minValue) {
        aggregate.minValue = m_state.value;
        aggregate.minTimeMs = start;
    }
    aggregate.hasValue = true;
}

void BucketAggregator::finishFold(Fold *fold) {
    HistoryAggregate &aggregate = fold->stats.aggregate;
    if (aggregate.validMs > 0) {
        aggregate.avgValue = fold->weighted / static_cast<double>(aggregate.validMs);
    }
    fold->stats.integral = fold->weighted / static_cast<double>(kMsPerHour);
}

/* 新桶从它的起点开始：起点处的状态是第一个样本；表底起点是到此为止最后一个可用读数。 */
void BucketAggregator::openBucket(int index) {
    m_index = index;
    m_bucket.stats = BucketStats();
    m_bucket.weighted = 0.0;
    m_bucket.stats.startMs = m_starts.at(index);
    m_bucket.stats.endMs = endOf(index);
    if (m_hasState && isGoodPoint(m_state)) {
        m_bucket.stats.sampleCount = 1;
        m_bucket.stats.sampleSum = m_state.value;
    }
    m_bucketEnergy = EnergyAccumulator(m_bucket.stats.startMs, m_bucket.stats.endMs);
    if (m_hasLastGood) {
        m_bucketEnergy.add(m_lastGood);
    }
}

void BucketAggregator::closeBucket() {
    finishFold(&m_bucket);
    m_bucket.stats.energy = m_bucketEnergy.result();
    if (m_sink == nullptr) {
        m_buckets.append(m_bucket.stats);
        return;
    }
    for (int i = 0; i < m_keyIndexes.size(); ++i) {
        if (!m_sink->onBucket(m_keyIndexes.at(i), m_index, m_bucket.stats)) {
            m_stopped = true;
            return;
        }
    }
}

/* 当前状态一直保持到 timeMs：整个区间记一段（不切开），各桶按边界切开记，跨过的桶依次交出。 */
void BucketAggregator::advanceTo(qint64 timeMs) {
    if (m_cursor >= timeMs) {
        return;
    }
    if (!m_totalStarted) {
        m_totalStarted = true;
        if (m_hasState && isGoodPoint(m_state)) {
            m_total.stats.sampleCount = 1;
            m_total.stats.sampleSum = m_state.value;
        }
    }
    foldInterval(&m_total, m_cursor, timeMs);
    while (m_cursor < timeMs && !m_stopped) {
        if (m_index < 0 || m_cursor == endOf(m_index)) {
            if (m_index >= 0) {
                closeBucket();
                if (m_stopped) {
                    return;
                }
            }
            openBucket(m_index + 1);
        }
        const qint64 end = qMin(timeMs, endOf(m_index));
        foldInterval(&m_bucket, m_cursor, end);
        m_cursor = end;
    }
}

void BucketAggregator::add(const HistoryPoint &point) {
    if (m_finished || m_stopped || point.timeMs > m_toMs) {
        return;
    }
    const qint64 fromMs = m_starts.first();
    if (point.timeMs > m_cursor) {
        advanceTo(point.timeMs);
        if (m_stopped) {
            return;
        }
    }
    const bool good = isGoodPoint(point);
    if (point.timeMs < m_toMs) {
        /* 变化点是样本：区间起点之后、与前一状态不同的点。正好在桶边界上的点归到后一个桶的起点状态。 */
        if (good && point.timeMs > fromMs && (!m_hasState || !sameState(m_state, point))) {
            ++m_total.stats.sampleCount;
            m_total.stats.sampleSum += point.value;
            if (point.timeMs < endOf(m_index)) {
                ++m_bucket.stats.sampleCount;
                m_bucket.stats.sampleSum += point.value;
            }
        }
        m_state = point;
        m_hasState = true;
    }
    if (good) {
        /* 表底的一步归到读数时刻所在的 (起点, 终点] 那个桶：正好在边界上的读数属于前一个桶。 */
        m_totalEnergy.add(point);
        if (point.timeMs > fromMs) {
            m_bucketEnergy.add(point);
        }
        m_lastGood = point;
        m_hasLastGood = true;
    }
}

void BucketAggregator::addAll(const QList<HistoryPoint> &points) {
    for (int i = 0; i < points.size() && !m_finished && !m_stopped; ++i) {
        add(points.at(i));
    }
}

void BucketAggregator::finish() {
    if (m_finished) {
        return;
    }
    advanceTo(m_toMs);
    if (!m_stopped && m_index >= 0) {
        closeBucket();
    }
    finishFold(&m_total);
    m_total.stats.energy = m_totalEnergy.result();
    m_finished = true;
}

bool BucketAggregator::stopped() const {
    return m_stopped;
}

const QVector<BucketStats> &BucketAggregator::buckets() const {
    return m_buckets;
}

const BucketStats &BucketAggregator::total() const {
    return m_total.stats;
}

QVector<BucketStats> aggregateBuckets(const QList<HistoryPoint> &points,
                                      const QList<qint64> &starts, qint64 toMs,
                                      BucketStats *total) {
    BucketAggregator aggregator(starts, toMs);
    aggregator.addAll(points);
    aggregator.finish();
    if (total != nullptr) {
        *total = aggregator.total();
    }
    return aggregator.buckets();
}

} // namespace hisstore
} // namespace arp
