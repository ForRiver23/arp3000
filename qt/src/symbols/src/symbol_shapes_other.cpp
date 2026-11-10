#include "symbol_shapes.h"

#include <QPointF>
#include <QVector>

namespace arp {
namespace symbols {
namespace detail {

namespace {

// 曲线与统计图共用的坐标轴：左轴与下轴。
void drawAxes(ShapeContext &ctx, const QColor &ink)
{
    ctx.line(12, 8, 12, 88, ink);
    ctx.line(12, 88, 90, 88, ink);
}

// 示意曲线的采样点。画成示意，不对应任何数据。
QVector<QPointF> sampleCurve()
{
    QVector<QPointF> points;
    points.append(QPointF(16, 70));
    points.append(QPointF(28, 40));
    points.append(QPointF(40, 58));
    points.append(QPointF(52, 24));
    points.append(QPointF(64, 46));
    points.append(QPointF(76, 30));
    points.append(QPointF(88, 36));
    return points;
}

void paintRealtimeCurve(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    drawAxes(ctx, ink);
    ctx.polyline(sampleCurve(), ink);
}

void paintHistCurve(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    drawAxes(ctx, ink);
    const QVector<QPointF> points = sampleCurve();
    ctx.polyline(points, ink);
    for (int i = 0; i < points.size(); ++i) {
        ctx.fillCircle(points.at(i).x(), points.at(i).y(), 2.0, ink);
    }
}

// 统计图：棒图，四根柱子对应最大、最小、平均和累计的示意。
void paintStatChart(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    drawAxes(ctx, ink);
    ctx.fillRect(18, 60, 10, 28, ink);
    ctx.fillRect(34, 44, 10, 44, ink);
    ctx.fillRect(50, 30, 10, 58, ink);
    ctx.fillRect(66, 50, 10, 38, ink);
}

// 光字牌：一块窗口，两行字位，不写字，只画字位。
void paintAnnunciatorPanel(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.rect(8, 20, 84, 60, ink);
    ctx.line(20, 38, 80, 38, ink);
    ctx.line(20, 62, 80, 62, ink);
}

// 信号灯：一圈灯罩，中间实心灯芯。
void paintSignalLamp(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.circle(50, 50, 44, ink);
    ctx.fillCircle(50, 50, 20, ink);
}

// 压板：虚线外框是软压板，实线外框是硬压板。投入为合位（红），退出为分位（绿）。
void paintStrap(ShapeContext &ctx, bool soft)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    if (soft) {
        ctx.dashedRect(6, 30, 88, 40, ink);
    } else {
        ctx.rect(6, 30, 88, 40, ink);
    }
    ctx.circle(24, 50, 5, ink);
    ctx.fillCircle(76, 50, 3, ink);
    if (ctx.state() == SymbolState::Open) {
        ctx.line(24, 50, 70, 34, pos, 1.2);
    } else {
        ctx.line(24, 50, 76, 50, pos, 1.2);
    }
}

} // namespace

void paintCurveShape(ShapeContext &ctx, SymbolKind kind)
{
    switch (kind) {
    case SymbolKindRealtimeCurve:
        paintRealtimeCurve(ctx);
        break;
    case SymbolKindHistCurve:
        paintHistCurve(ctx);
        break;
    case SymbolKindStatChart:
        paintStatChart(ctx);
        break;
    default:
        break;
    }
}

void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind)
{
    switch (kind) {
    case SymbolKindAnnunciatorPanel:
        paintAnnunciatorPanel(ctx);
        break;
    case SymbolKindSignalLamp:
        paintSignalLamp(ctx);
        break;
    case SymbolKindSoftStrap:
        paintStrap(ctx, true);
        break;
    case SymbolKindHardStrap:
        paintStrap(ctx, false);
        break;
    default:
        break;
    }
}

} // namespace detail
} // namespace symbols
} // namespace arp
