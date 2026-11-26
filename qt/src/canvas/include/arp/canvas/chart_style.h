#ifndef ARP_CANVAS_CHART_STYLE_H
#define ARP_CANVAS_CHART_STYLE_H

#include "arp/canvas/export.h"

#include <QColor>
#include <QList>
#include <QString>
#include <QtGlobal>

class QDataStream;

namespace arp {
namespace canvas {

enum class ChartElementKind;
struct CanvasElement;

/*
 * 曲线、统计图元件的图表配置（用户 2026-11-17 给的 NS3000「历史曲线配置」截图，「曲线统计图要能
 * 配置曲线数量与 xy 轴分辨率与各线路颜色」）。存在画面内容里（格式版本 16），不新造数据库列。
 */

/* 一条曲线。signalId 是关联的遥测（RTANALOG.YCSIGNALID），0 表示没关联。 */
struct ChartCurve {
    QString name;
    QColor color;
    int refreshMinutes = 1;
    // 样式：0 折线、1 阶梯、2 柱形。
    int style = 0;
    // 值类型：0 时刻值、1 平均值、2 最大值、3 最小值。
    int valueType = 0;
    double yScale = 1.0;
    qint64 signalId = 0;
    QString signalName;
};

struct ChartStyle {
    QString title;
    // 曲线类型：0 实时、1 日曲线、2 月曲线、3 年曲线。
    int curveType = 0;
    // 图例位置：0 顶部、1 底部、2 左侧、3 右侧。
    int legendPosition = 0;
    QColor titleColor;
    QColor backgroundColor;
    QColor rulerColor;
    QColor textColor;
    bool showTitle = true;
    bool showLegend = true;
    bool showRuler = true;
    bool showBackground = true;
    bool showDate = false;
    // X 轴：日曲线是 0～24 小时，刻度 1；实时曲线是最近若干分钟。
    double xMin = 0.0;
    double xMax = 24.0;
    double xTick = 1.0;
    double yMin = 0.0;
    double yMax = 100.0;
    double yTick = 10.0;
    QList<ChartCurve> curves;
};

/* 某种曲线元件（GRAID 3001 实时、3002 历史、3003 统计）的缺省配置：
 * 标题、一条曲线、轴的范围和刻度。 */
ARP_CANVAS_EXPORT ChartStyle defaultChartStyle(qint64 graId);
/* 第 i 条曲线的缺省颜色（与运行曲线窗的曲线色一致）。 */
ARP_CANVAS_EXPORT QColor defaultCurveColor(int index);
/* 曲线条数改了：多出来的按缺省补，少了的从后面去掉。 */
ARP_CANVAS_EXPORT void resizeCurves(ChartStyle *style, int count);

/* 曲线元件的种类：图表配置里记的；没有时按 GRAID（图元库拖出来的只有 GRAID）。
 * 不是曲线元件返回 None。 */
ARP_CANVAS_EXPORT ChartElementKind chartKindOf(const CanvasElement &element);
/* 画图用的配置：配过的照用，没配过的按种类取缺省。 */
ARP_CANVAS_EXPORT ChartStyle chartStyleOf(const CanvasElement &element);

ARP_CANVAS_EXPORT void writeChartStyle(QDataStream &stream, const ChartStyle &style);
ARP_CANVAS_EXPORT void readChartStyle(QDataStream &stream, ChartStyle *style);

ARP_CANVAS_EXPORT bool operator==(const ChartCurve &a, const ChartCurve &b);
ARP_CANVAS_EXPORT bool operator==(const ChartStyle &a, const ChartStyle &b);
inline bool operator!=(const ChartStyle &a, const ChartStyle &b) { return !(a == b); }

}  // namespace canvas
}  // namespace arp

#endif
