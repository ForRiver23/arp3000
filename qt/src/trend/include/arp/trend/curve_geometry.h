#ifndef ARP_TREND_CURVE_GEOMETRY_H
#define ARP_TREND_CURVE_GEOMETRY_H

#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_point.h"

#include <QList>
#include <QPointF>
#include <QString>

namespace arp {
namespace trend {

/* 曲线的画法：阶梯（每个点的值保持到下一个点，同存储语义）或折线（相邻点直连）。 */
enum class LineStyle { Step, Line };

/*
 * 曲线在 [fromMs, toMs) 上能画的连续段，数据坐标（x 毫秒、y 值）。品质不可用（阻塞、非当前值、无效、NaN）
 * 和没有数据的地方断开，前后两段不连（docs/ui/curve-query.md 第 4.2 节）。阶梯时每个点先横后竖。
 * 最后一段延到 toMs（值保持到区间末）。
 */
QList<QList<QPointF> > curveRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                 qint64 toMs, LineStyle style);
/* 不可用或没有数据的区间（底带）。 */
QList<hisstore::TimeInterval> curveGaps(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                        qint64 toMs);
/* 遥脉表底变小（回零或换表）的时刻：(fromMs, toMs] 内相邻两个可用读数后者小于前者的那个点。 */
QList<qint64> energyResets(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs);

/* 某时刻的读数：不晚于 timeMs 的最后一个点；found 为假表示之前没有数据。 */
hisstore::HistoryPoint pointAt(const QList<hisstore::HistoryPoint> &points, qint64 timeMs,
                               bool *found);

/* 长跨度时每个像素列一桶：最大、最小、时间加权平均；没有可用数据的列 valid 为假。 */
struct EnvelopeColumn {
    qint64 startMs = 0;
    qint64 endMs = 0;
    bool valid = false;
    double minimum = 0.0;
    double maximum = 0.0;
    double average = 0.0;
};
QList<EnvelopeColumn> envelope(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                               qint64 toMs, int columns);

/* 纵轴范围：在 [low, high] 外留 5% 边距再取整到好看的刻度；low == high 时上下各放开一点。 */
void niceRange(double low, double high, double *outLow, double *outHigh, double *step);
/* 时间刻度：按本机时间对齐，相邻刻度间隔不小于 minSpacingMs。stepMs 返回刻度间隔。 */
QList<qint64> timeTicks(qint64 fromMs, qint64 toMs, qint64 minSpacingMs, qint64 *stepMs);
/* 刻度文字：秒级间隔写「HH:mm:ss」，日以下写「HH:mm」，日以上写「MM-dd」。 */
QString tickLabel(qint64 timeMs, qint64 stepMs);

}  // namespace trend
}  // namespace arp

#endif
