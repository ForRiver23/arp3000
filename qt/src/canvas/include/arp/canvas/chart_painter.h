#ifndef ARP_CANVAS_CHART_PAINTER_H
#define ARP_CANVAS_CHART_PAINTER_H

#include "arp/canvas/export.h"

#include "arp/canvas/chart_style.h"

#include <QList>
#include <QPointF>
#include <QVector>
#include <QtGlobal>

class QPainter;
class QRectF;

namespace arp {
namespace canvas {

/* 一条曲线的数据：x 是横轴上的值（实时曲线是分钟，日曲线是小时，月曲线是日，年曲线是月），
 * y 是原始数值（画的时候再乘曲线的 Y 比例）。缺数用 NaN，画折线时在那里断开。 */
typedef QVector<QPointF> ChartSeries;

/*
 * 曲线、统计图元件按画面上的实际尺寸画成一张完整的图（用户 2026-11-17「曲线与柱形图拖动显示效果
 * 还是半成品」，照 NS3000 运行曲线截图）：底色、居中的标题、带色块的图例、按刻度的标尺网格、
 * 纵轴两位小数的刻度值、横轴刻度值、日期，各条曲线按自己的颜色和样式（折线、阶梯、柱形）画。
 * clockEndMs 大于 0 时横轴按时刻写：右端是这个时刻，刻度写「时:分」（实时曲线）。
 */
ARP_CANVAS_EXPORT void paintChart(QPainter *painter, const QRectF &rect, const ChartStyle &style,
                const QList<ChartSeries> &series, qint64 clockEndMs = 0);

/* 编辑画面上的示意数据：每条曲线一段平滑起伏，落在纵轴范围中间，看得出各条线的颜色和样式。 */
ARP_CANVAS_EXPORT QList<ChartSeries> sampleChartSeries(const ChartStyle &style);

/* 自检用：paintChart 在 rect 里画曲线的区域（扣掉标题、图例、刻度值）。 */
ARP_CANVAS_EXPORT QRectF chartPlotRect(const QRectF &rect, const ChartStyle &style);

}  // namespace canvas
}  // namespace arp

#endif
