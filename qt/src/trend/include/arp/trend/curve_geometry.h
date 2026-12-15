#ifndef ARP_TREND_CURVE_GEOMETRY_H
#define ARP_TREND_CURVE_GEOMETRY_H

#include "arp/hisstore/history_aggregate.h"
#include "arp/hisstore/history_point.h"

#include <QList>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>

#include <cmath>

namespace arp {
namespace trend {

/* 曲线点有效性：品质可用且数值有限（同时拦截 NaN 与 ±Inf）。 */
inline bool isGoodPoint(const hisstore::HistoryPoint &point) {
    return hisstore::isGoodPoint(point) && std::isfinite(point.value);
}

/* 曲线的画法：阶梯（每个点的值保持到下一个点，同存储语义）或折线（相邻点直连）。 */
enum class LineStyle { Step, Line };
/*
 * 数据点的画法（照 PlotJuggler 的「线加点」「只画点」）：不画；在线上标出真实的数据点（点稀时才标，
 * 每 4 个像素不到一个点时只画线），看清哪里真有采样、哪里是保持；只画点、不连线。
 */
enum class PointStyle { None, Marked, Only };

/*
 * 曲线在 [fromMs, toMs) 上能画的连续段，数据坐标（x 毫秒、y 值）。品质不可用（阻塞、非当前值、无效、NaN）
 * 和没有数据的地方断开，前后两段不连（docs/ui/curve-query.md 第 4.2 节）。阶梯时每个点先横后竖。
 * 最后一段延到 toMs（值保持到区间末）。
 */
QList<QList<QPointF> > curveRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                 qint64 toMs, LineStyle style);
/*
 * 画到屏幕上的连续段（像素坐标，area 是绘图区，纵轴 [low, high]）：段的分法同 curveRuns，但一个像素列
 * 里最多留 4 个点（列里的第一个、最小、最大、最后一个，按先后），画出来与逐点画一样，一年的分钟数据
 * 也只画几千个点（改前逐点画，31 天 8 条曲线重画一次要 9 秒）。
 */
QList<QPolygonF> pixelRuns(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                           LineStyle style, const QRectF &area, double low, double high);
/* 真实数据点的位置（像素坐标）：[fromMs, toMs) 里可用的点，一个像素列最多留 4 个（同 pixelRuns）。 */
QPolygonF pixelPoints(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                      const QRectF &area, double low, double high);
/* 不可用或没有数据的区间（底带）。 */
QList<hisstore::TimeInterval> curveGaps(const QList<hisstore::HistoryPoint> &points, qint64 fromMs,
                                        qint64 toMs);
/* [fromMs, toMs) 上可用值的最小、最大（含区间开头承接的值）；没有可用值时返回假。只扫这一段。 */
bool valueRange(const QList<hisstore::HistoryPoint> &points, qint64 fromMs, qint64 toMs,
                double *low, double *high);

/* 第一个晚于 timeMs 的点的下标（points 按时间升序，二分查找）；都不晚于时返回 points.size()。 */
int upperIndex(const QList<hisstore::HistoryPoint> &points, qint64 timeMs);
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
