#ifndef ARP_HISSTORE_HISTORY_QUERY_H
#define ARP_HISSTORE_HISTORY_QUERY_H

#include "arp/hisstore/export.h"

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/energy_delta.h"
#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_backend.h"

#include <QList>
#include <QString>

namespace arp {
namespace hisstore {

/* 一条历史登记：LINKID（HTDAYSTORE.ID）和存储方式（HTDAYSTORE.STOREMODE）。 */
struct SeriesKey {
    qint64 linkId;
    int storeMode;

    SeriesKey(qint64 link = 0, int mode = 0)
        : linkId(link)
        , storeMode(mode)
    {
    }
};

/*
 * 历史查询，与存储后端无关。只通过 HistoryBackend::readSegments 读数据。
 *
 * 语义（阶梯保持）：每个变化点的值保持到下一个点。
 *  - valueAt(t)：t 时刻之前（含 t）最后一个点。found 为假表示之前没有任何点。
 *    返回的点的 quality 可能是不可用品质，调用方用 isGoodPoint 判断。
 *  - rawRange(t1, t2)：区间开头是 t1 时刻的值（带上 t1 之前的最后一个点，时间记为 t1），
 *    之后是 (t1, t2) 内的全部变化点。这样不需要读前面的数据就能还原整段。
 *  - aggregate(t1, t2)：见 HistoryAggregate。invalid 返回区间内不可用的时间段。
 *  - energyDelta(t1, t2)：遥脉表底在 (t1, t2] 上的增量和回零段，见 EnergyDelta。读到 t2（含），
 *    逐段累计，不把区间里的点都装进内存。起点读数同样只在 t1 所在段和前一段里找。
 *  - buckets：按桶聚合（BucketStats：平均、最大、最小、末值、累计、时间加权平均、有效占比），
 *    逐段读、逐点累计（BucketAggregator），内存里只有一段的点和一个桶的中间结果，长区间不必把
 *    原始点全读进来。多个登记同一组桶时同一 storeMode 的一次读。
 *  - rawRanges：多个登记同一区间，每个登记的结果与 rawRange 相同。同一 storeMode 的登记经
 *    HistoryBackend::streamSegments 一次读（关系库是一条语句），不逐个登记往返。
 *
 * 边界：区间 [t1, t2) 与段边界无关。查询读取 t1 所在段和前一段，
 * 因为每段开头都有承接前值的点（分钟级每个时段都有点，秒级段的第一个点在段起点），
 * 所以只回溯一段就够。t1 之前两段以外的值不会被查到。
 */
class ARP_HISSTORE_QUERY_EXPORT HistoryQuery {
public:
    explicit HistoryQuery(HistoryBackend *backend);

    bool valueAt(qint64 linkId, int storeMode, qint64 timeMs, HistoryPoint *out, bool *found,
                 QString *error);

    bool rawRange(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                  QList<HistoryPoint> *out, QString *error);

    bool aggregate(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                   HistoryAggregate *out, QList<TimeInterval> *invalid, QString *error);

    bool energyDelta(qint64 linkId, int storeMode, qint64 t1, qint64 t2, EnergyDelta *out,
                     QString *error);

    /*
     * 按桶聚合：桶是 starts（严格升序，见 bucketStarts）到 toMs。逐桶交给 sink（同一登记的桶按时间
     * 先后，不同登记之间先后不定）；totals 与 keys 一一对应，是整个区间的统计（可为空指针）。
     * sink 要求停止时返回假，error 写「查询已停止」。读到 toMs（含），表底增量含终点读数。
     */
    bool buckets(const QList<SeriesKey> &keys, const QList<qint64> &starts, qint64 toMs,
                 BucketSink *sink, QList<BucketStats> *totals, QString *error);
    /* 一个登记，逐桶结果放进 out；total 可为空指针。 */
    bool buckets(qint64 linkId, int storeMode, const QList<qint64> &starts, qint64 toMs,
                 QList<BucketStats> *out, BucketStats *total, QString *error);

    /* out 与 keys 一一对应；同一个登记在 keys 里出现几次就给几份。 */
    bool rawRanges(const QList<SeriesKey> &keys, qint64 fromMs, qint64 toMs,
                   QList<QList<HistoryPoint> > *out, QString *error);

private:
    bool collect(qint64 linkId, int storeMode, qint64 fromMs, qint64 toMs,
                 QList<HistoryPoint> *points, QString *error);

    HistoryBackend *m_backend;
};

} // namespace hisstore
} // namespace arp

#endif
