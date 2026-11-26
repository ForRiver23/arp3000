#ifndef ARP_HISSTORE_BUCKET_AGGREGATE_H
#define ARP_HISSTORE_BUCKET_AGGREGATE_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_point.h"

#include <QList>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace hisstore {

/* 桶宽：按本机时间对齐的分钟、整点、零点。 */
enum class BucketWidth { Minute, Hour, Day };

/* 一个桶的取值：平均、最大、最小、末值、累计、时间加权平均、有效占比。 */
enum class BucketValue { Average, Maximum, Minimum, Last, Sum, Weighted, ValidRatio };

/*
 * [fromMs, toMs) 按 width 分桶的起点：第一个是 fromMs，之后是本机时间的分钟、整点或零点边界，
 * 都早于 toMs；第 i 个桶是 [起点 i, 起点 i+1)，最后一个到 toMs。夏令时切换那天按本机时间对齐
 * （那天的桶可能是 23 或 25 小时）。toMs 不晚于 fromMs 时为空。
 */
ARP_HISSTORE_QUERY_EXPORT QList<qint64> bucketStarts(qint64 fromMs, qint64 toMs, BucketWidth width);

/*
 * 一个桶 [startMs, endMs) 的统计。
 *  - aggregate：时间加权部分（最大、最小及时刻、时间加权平均、首、末、可用与不可用时长），
 *    与 aggregatePoints 在同一区间上的结果按位相同。
 *  - 样本：桶起点的值和桶内的变化点（与前一状态相同的点不算变化，同 rawRange），只计品质可用的。
 *    mean() 是样本的算术平均，没有样本时取时间加权平均。
 *  - integral：遥测的累计，对时间的积分 ∑(v·Δt)，单位值·小时。
 *  - energy：遥脉的累计，表底在 (startMs, endMs] 上的增量和回零段，同 energyDelta。
 */
struct ARP_HISSTORE_QUERY_EXPORT BucketStats {
    qint64 startMs;
    qint64 endMs;
    HistoryAggregate aggregate;
    int sampleCount;
    double sampleSum;
    double integral;
    EnergyDelta energy;

    BucketStats();
    double mean() const;
    /* 可用时长占桶长的比例。 */
    double validRatio() const;
    /*
     * 取值。meter 为真（遥脉）时累计取表底增量，否则取积分。返回假表示这一桶没有这个值
     * （没有可用时间；末值还要求最后一段可用）；有效占比总有值。
     */
    bool value(BucketValue which, bool meter, double *out) const;
};

/*
 * 逐桶接收 BucketAggregator 和 HistoryQuery::buckets 的结果，桶按时间先后到来。
 * keyIndex 是登记在查询的 keys 里的下标（同一登记在 keys 里出现几次就给几次）。
 * onBucket 返回假时聚合停止（例如查询被新的查询取代），之后不再有结果。
 */
class ARP_HISSTORE_QUERY_EXPORT BucketSink {
public:
    virtual ~BucketSink();
    virtual bool onBucket(int keyIndex, int bucketIndex, const BucketStats &bucket) = 0;
};

/*
 * 按桶聚合，一遍扫过点，不回头：点按时间升序逐个加入，每个桶算完就交出（或留在 buckets()），
 * 所以长区间可以逐段读、逐段加入，内存里不必有整个区间的点。total() 是整个区间
 * [starts.first(), toMs) 的统计，时间加权部分不按桶切开，与 aggregatePoints 按位相同。
 * 区间起点（含）之前的点只用来定起始状态和表底起点；晚于 toMs 的点不起作用；toMs 时刻的点
 * 只计入表底增量（终点含 toMs）。
 */
class ARP_HISSTORE_QUERY_EXPORT BucketAggregator {
public:
    /*
     * starts 严格升序，toMs 晚于最后一个起点。sink 为空时逐桶结果留在 buckets()；
     * 不为空时逐桶交给 sink，keyIndexes 是交出时带的下标（每个下标交一次）。
     */
    BucketAggregator(const QList<qint64> &starts, qint64 toMs, BucketSink *sink = nullptr,
                     const QList<int> &keyIndexes = QList<int>());

    void add(const HistoryPoint &point);
    void addAll(const QList<HistoryPoint> &points);
    /* 把最后的状态延到 toMs，交出最后一个桶。之后 add 不起作用。 */
    void finish();
    /* sink 要求停止后为真。 */
    bool stopped() const;

    const QVector<BucketStats> &buckets() const;
    const BucketStats &total() const;

private:
    struct Fold {
        BucketStats stats;
        double weighted;
    };

    qint64 endOf(int index) const;
    void advanceTo(qint64 timeMs);
    void openBucket(int index);
    void closeBucket();
    void foldInterval(Fold *fold, qint64 start, qint64 end) const;
    static void finishFold(Fold *fold);

    QVector<qint64> m_starts;
    qint64 m_toMs;
    BucketSink *m_sink;
    QList<int> m_keyIndexes;
    int m_index;
    qint64 m_cursor;
    bool m_hasState;
    HistoryPoint m_state;
    bool m_hasLastGood;
    HistoryPoint m_lastGood;
    bool m_finished;
    bool m_stopped;
    bool m_totalStarted;
    Fold m_bucket;
    Fold m_total;
    EnergyAccumulator m_bucketEnergy;
    EnergyAccumulator m_totalEnergy;
    QVector<BucketStats> m_buckets;
};

/* 在按时间升序的 points 上按桶聚合（内存里的点，如曲线的包络、导出）。total 可为空指针。 */
ARP_HISSTORE_QUERY_EXPORT QVector<BucketStats> aggregateBuckets(const QList<HistoryPoint> &points,
                                      const QList<qint64> &starts, qint64 toMs,
                                      BucketStats *total);

} // namespace hisstore
} // namespace arp

#endif
