#ifndef ARP_HISTORY_SAMPLE_DATA_H
#define ARP_HISTORY_SAMPLE_DATA_H

#include "arp/hisstore/bucket_aggregate.h"
#include "arp/hisstore/history_point.h"
#include "arp/history/registrations.h"

#include <QDateTime>
#include <QList>
#include <QString>

#include <functional>

namespace arp {
namespace db {
class Database;
}
namespace hisstore {
class HistoryQuery;
}

namespace history {

/* 采样值页的粒度：原始（各点变化点的并集）、分钟、小时、日（按本机时间对齐）。 */
enum class Granularity { Raw, Minute, Hour, Day };
/* 分钟、小时、日粒度每段取什么值。累计：遥测是对时间的积分（值·小时），遥脉是表底的增量。 */
enum class BucketValue { Average, Maximum, Minimum, Last, Sum };

/* 一个点在查询区间里的数据：hisstore rawRange 的结果，按时间升序，第一个点在区间起点（承接前值）。 */
struct PointSeries {
    HTDAYSTORE registration;
    QList<hisstore::HistoryPoint> points;
};

struct SampleCell {
    bool hasValue = false;
    double value = 0.0;
    QString quality;
    bool good = false;
    bool held = false;
};

struct SampleRow {
    qint64 timeMs = 0;
    QList<SampleCell> cells;
};

/* 越限记录（HTBREAKLIMITLOG）的一条，字段名同原列；ENDTIME 无效表示没有写恢复时间。 */
struct LimitRecord {
    qint64 BREAKLIMITTYPE = 0;
    QDateTime STARTTIME;
    QDateTime ENDTIME;
    qint64 RECOVERD = 0;
};

/* 一次越限与查询区间的交。 */
struct LimitSpan {
    qint64 type = 0;
    qint64 startMs = 0;
    qint64 endMs = 0;
    bool open = false;
};

struct LimitSummary {
    int upperCount = 0;
    qint64 upperMs = 0;
    int lowerCount = 0;
    qint64 lowerMs = 0;
    QList<LimitSpan> spans;
};

struct PointStats {
    bool hasValue = false;
    double maximum = 0.0;
    qint64 maximumMs = 0;
    double minimum = 0.0;
    qint64 minimumMs = 0;
    double mean = 0.0;
    double weighted = 0.0;
    bool hasSum = false;
    double sum = 0.0;
    int resets = 0;
    double validRatio = 0.0;
    bool hasLimits = false;
    LimitSummary limits;
};

/* 品质文字：正常、无效、非当前值、封锁、置数；值是 NaN 而品质没有标时写缺数。 */
QString qualityText(qint64 quality, double value);
/* 各段的起点，按本机时间对齐，第一段从 fromMs 起（不对齐时第一段短一些）。 */
QList<qint64> bucketStarts(qint64 fromMs, qint64 toMs, Granularity granularity);
/*
 * 一段的格子：按 value 取 hisstore 分桶的值（平均是时间加权平均），没有可用时间时写「缺数」，
 * 段里部分时间不可用时品质写「部分缺数」。meter 为真（遥脉）时累计取表底增量。
 */
SampleCell bucketCell(const hisstore::BucketStats &bucket, BucketValue value, bool meter);
/*
 * 表格的行。原始粒度：各点变化点时刻的并集，没变化的点沿用上一个值（held）；其余粒度每段一行，
 * 按 value 取值，段里部分时间不可用时品质写「部分缺数」。最多 rowLimit 行，超出时 truncated 为真。
 */
QList<SampleRow> buildRows(const QList<PointSeries> &series, qint64 fromMs, qint64 toMs,
                           Granularity granularity, BucketValue value, int rowLimit,
                           bool *truncated);
/*
 * 区间 [fromMs, toMs) 上的统计；越限另由 summarizeLimits 填。遥脉的累计是 hisstore::energyDelta
 * 算的表底增量（回零或换表那段不计入，resets 是这样的段数）。
 */
PointStats computeStats(const PointSeries &series, qint64 fromMs, qint64 toMs);
/* 同上，由 hisstore 分桶的整个区间统计换算。 */
PointStats statsOf(const hisstore::BucketStats &total, bool meter);

/* 采样值页一次查询的结果：表格的行（最多 rowLimit 行）和每个点一行的统计（越限另填）。 */
struct SampleResult {
    QList<SampleRow> rows;
    bool truncated = false;
    QList<PointStats> stats;
};

/*
 * 采样值页的一次查询。原始粒度经 hisstore 多登记一次读原始点；分钟、小时、日粒度用 hisstore 的
 * 按桶聚合逐段读、一遍算，不把原始点读进内存，表格只留前 rowLimit 行，统计按整个区间。
 * cancelled 不为空时分桶途中问它，为真就停下（查询被新的取代了）。
 */
bool querySamples(hisstore::HistoryQuery *query, const QList<HTDAYSTORE> &points, qint64 fromMs,
                  qint64 toMs, Granularity granularity, BucketValue value, int rowLimit,
                  SampleResult *out, QString *error,
                  const std::function<bool()> &cancelled = std::function<bool()>());

/*
 * 越限次数与时长（docs/ui/history-query.md 第 5 节）：按 scada 写的越限记录算，不按现在的限值重算。
 * BREAKLIMITTYPE 按 scada 的定义（arp/scada/records.h 的 break_limit）：1 越上限、3 越上上限算上限类，
 * 2 越下限、4 越下下限算下限类，其余（5 突变）不计。时长是每条 [STARTTIME, ENDTIME) 与区间的交；
 * 没恢复的（RECOVERD 为 0 且没有 ENDTIME）计到区间末或 nowMs，取早的。
 */
LimitSummary summarizeLimits(const QList<LimitRecord> &records, qint64 fromMs, qint64 toMs,
                             qint64 nowMs);
bool isUpperLimit(qint64 type);
bool isLowerLimit(qint64 type);
/* 越限类型的文字；不认识的写「越限类型 N」。 */
QString limitTypeText(qint64 type);
/* 读一个遥测点与区间有交的越限记录（HTBREAKLIMITLOG 的 SIGTYPE、SIGNALID）。 */
bool loadLimitRecords(db::Database *db, qint64 sigType, qint64 signalId, const QDateTime &from,
                      const QDateTime &to, QList<LimitRecord> *out, QString *error);
/* 时长写成「时:分:秒」，超过一天写「N 天 时:分:秒」。 */
QString durationText(qint64 ms);

}  // namespace history
}  // namespace arp

#endif
