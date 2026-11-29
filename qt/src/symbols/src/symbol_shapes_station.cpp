#include "symbol_shapes.h"

#include <QPointF>
#include <QVector>

#include <cmath>

namespace arp {
namespace symbols {
namespace detail {

namespace {

// 竖向箭头的箭头片（实心三角），尖在 (x, y)，开口朝 dir 的反方向。dir 是单位向量（设计坐标）。
void arrowHead(ShapeContext &ctx, qreal x, qreal y, qreal dx, qreal dy, const QColor &color)
{
    const qreal len = 9.0;
    const qreal half = 4.5;
    const QPointF base(x - dx * len, y - dy * len);
    QVector<QPointF> head;
    head << QPointF(x, y) << QPointF(base.x() - dy * half, base.y() + dx * half)
         << QPointF(base.x() + dy * half, base.y() - dx * half);
    fillPolygon(ctx, head, color);
}

// 直流符号：一道实线、下面一道三段虚线（GB/T 4728 的直流），左起 x，宽 width。
void dcMark(ShapeContext &ctx, qreal x, qreal y, qreal width, const QColor &color)
{
    ctx.line(x, y, x + width, y, color);
    const qreal dash = width / 5.0;
    for (int i = 0; i < 3; ++i) {
        ctx.line(x + dash * 2.0 * i, y + 6, x + dash * (2.0 * i + 1.0), y + 6, color);
    }
}

// 变流器方框加对角线（GB/T 4728 变流器的画法），上下两根引线。
void converterBox(ShapeContext &ctx, const QColor &ink)
{
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 56, ink, 1.1);
    ctx.line(22, 78, 78, 22, ink, 0.8);
    ctx.line(50, 78, 50, 100, ink);
}

// 熔断器：竖放的窄矩形，引线贯通矩形中线（GB/T 4728 熔断器）。
void paintFuse(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 100, ink);
    ctx.rect(40, 30, 20, 40, ink, 1.1);
}

// 负荷开关：同隔离开关的上下引线与绕支点转动的刀片，固定触头处是一个小圆（灭弧触头，GB/T 4728
// 负荷开关的限定符号），与隔离开关的横杠一眼分开。合位刀片竖直顶到小圆，分位斜开约 30°。
// 刀片取位置色（合红、分绿、不定品红）。
void paintLoadSwitch(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    ctx.line(50, 0, 50, 29, ink);
    ctx.circle(50, 34, 5, ink);
    ctx.line(50, 75, 50, 100, ink);
    ctx.circle(50, 72, 3, ink);
    if (ctx.state() == SymbolState::Open) {
        ctx.line(50, 72, 68, 44, pos, 1.2);
    } else {
        ctx.line(50, 72, 50, 39, pos, 1.2);
    }
}

// 双分裂变压器：上面一个高压绕组圈，下面左右两个分开的低压分裂绕组圈（两圈互不相交，表示
// 两路低压各自引出），高压取本侧电压色，两个低压圈取低压侧电压色。接线方式：高压画在上圈，
// 两个分裂绕组各画在自己圈里（SymbolLook::windings 的 1、2）。
void paintSplitTransformer(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor high = ctx.ink();
    const QColor low = ctx.lowSideInk();
    ctx.line(50, 0, 50, 15, high);
    ctx.circle(50, 34, 19, high);
    ctx.circle(34, 63, 14, low);
    ctx.circle(66, 63, 14, low);
    ctx.line(34, 77, 34, 100, low);
    ctx.line(66, 77, 66, 100, low);
    paintWinding(ctx, 50, 28, 6, look.windings[0], high);
    paintWinding(ctx, 32, 67, 5, look.windings[1], low);
    paintWinding(ctx, 68, 67, 5, look.windings[2], low);
}

// 自耦变压器（GB/T 4728 单线图）：一个大绕组圈（公共绕组，低压侧色），顶上骑一段小圆弧（串联
// 绕组，高压侧色），小弧与大圈的交点就是抽头；与两个等大圆相交的双绕组变压器一眼分开。
// 引线从小弧顶、大圈底引出。
void paintAutoTransformer(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor high = ctx.ink();
    const QColor low = ctx.lowSideInk();
    ctx.line(50, 0, 50, 22, high);
    // 小圆心 (50,34) 半径 12 与大圆心 (50,58) 半径 22 交在圆心下方 4.9 处，从小圆心看是 -24.2°
    // 和 204.2°；只画落在大圈外面的那一段。
    ctx.arc(50, 34, 12, -24.2, 228.4, high);
    ctx.circle(50, 58, 22, low);
    ctx.line(50, 80, 50, 100, low);
    paintWinding(ctx, 50, 61, 8, look.windings[2], low);
    paintWinding(ctx, 50, 30, 4, look.windings[0], high);
}

// 消弧线圈：可调电抗线圈（四个右凸的半圆，一支斜箭头穿过表示可调），下端接地。
void paintArcSuppressionCoil(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 18, ink);
    for (int i = 0; i < 4; ++i) {
        ctx.arc(50, 24 + 12 * i, 6, 90, -180, ink);
    }
    ctx.line(50, 66, 50, 76, ink);
    ctx.line(34, 64, 64, 22, ink, 0.9);
    arrowHead(ctx, 66, 19, 0.581, -0.814, ink);
    earthSymbol(ctx, 78);
}

// 接地电阻：竖放的电阻体（矩形），下端接地。
void paintGroundingResistor(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 24, ink);
    ctx.rect(41, 24, 18, 42, ink, 1.1);
    ctx.line(50, 66, 50, 76, ink);
    earthSymbol(ctx, 78);
}

// 电动机：圆内一个矢量的 M（一笔画，尖角相接）。
void paintMotor(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 26, ink);
    ctx.circle(50, 50, 24, ink);
    ctx.cornerPath(QVector<QPointF>() << QPointF(38, 62) << QPointF(38, 38) << QPointF(50, 54)
                                      << QPointF(62, 38) << QPointF(62, 62),
                   ink);
}

// 一般负荷：引线下端一个尖朝下的空心三角（负荷符号）。
void paintLoad(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 40, ink);
    ctx.cornerPath(QVector<QPointF>() << QPointF(30, 40) << QPointF(70, 40) << QPointF(50, 80),
                   ink, 1.2, true);
}

// 阻波器：主线圈（四个右凸的半圆）串在线路上，左侧并联一条调谐支路，支路中间一个电容器。
void paintWaveTrap(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    for (int i = 0; i < 4; ++i) {
        ctx.arc(50, 29 + 14 * i, 7, 90, -180, ink);
    }
    ctx.line(50, 78, 50, 100, ink);
    ctx.cornerPath(QVector<QPointF>() << QPointF(50, 26) << QPointF(28, 26) << QPointF(28, 46),
                   ink, 0.9);
    ctx.cornerPath(QVector<QPointF>() << QPointF(28, 54) << QPointF(28, 74) << QPointF(50, 74),
                   ink, 0.9);
    ctx.line(18, 46, 38, 46, ink, 1.3);
    ctx.line(18, 54, 38, 54, ink, 1.3);
}

// SVC 静止无功补偿器（TCR + FC 的单线画法）：同 SVG 的变流器方框风格（无对角线），框里上下两根
// 汇流线之间并两支：左支是双向晶闸管（两个相反的实心三角）串电抗线圈（晶闸管控制电抗器），右支是
// 固定电容器（两道极板）。
void paintSvc(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 56, ink, 1.1);
    ctx.line(50, 78, 50, 100, ink);
    ctx.line(50, 22, 50, 29, ink);
    ctx.line(38, 29, 62, 29, ink);
    ctx.line(50, 71, 50, 78, ink);
    ctx.line(38, 71, 62, 71, ink);
    // 左支：双向晶闸管，上下两道横杠夹两个相反的三角。
    ctx.line(38, 29, 38, 33, ink);
    ctx.line(31, 33, 45, 33, ink);
    fillPolygon(ctx, QVector<QPointF>() << QPointF(31, 34) << QPointF(38, 34) << QPointF(34.5, 44),
                ink);
    fillPolygon(ctx, QVector<QPointF>() << QPointF(38, 44) << QPointF(45, 44) << QPointF(41.5, 34),
                ink);
    ctx.line(31, 45, 45, 45, ink);
    ctx.line(38, 45, 38, 49, ink);
    for (int i = 0; i < 3; ++i) {
        ctx.arc(38, 52.5 + 6.0 * i, 3, 90, -180, ink);
    }
    ctx.line(38, 67.5, 38, 71, ink);
    // 右支：电容器。
    ctx.line(62, 29, 62, 46, ink);
    ctx.line(54, 46, 70, 46, ink, 1.3);
    ctx.line(54, 54, 70, 54, ink, 1.3);
    ctx.line(62, 54, 62, 71, ink);
}

// 充电机（整流，交流变直流）：变流器方框，左上交流（正弦）、右下直流，中间一支单向箭头指向直流。
void paintCharger(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    converterBox(ctx, ink);
    sineWave(ctx, 26, 31, 15, 4, ink);
    dcMark(ctx, 58, 66, 15, ink);
    ctx.line(40, 40, 55, 55, ink);
    arrowHead(ctx, 60, 60, 0.707, 0.707, ink);
}

// 储能变流器 PCS（交直流双向变换）：同充电机的方框和交直流标记，中间换成双向箭头，与只能
// 直流变交流的光伏逆变器（左上直流、右下交流）一眼分开。
void paintPcs(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    converterBox(ctx, ink);
    sineWave(ctx, 26, 31, 15, 4, ink);
    dcMark(ctx, 58, 66, 15, ink);
    ctx.line(44, 44, 56, 56, ink);
    arrowHead(ctx, 60, 60, 0.707, 0.707, ink);
    arrowHead(ctx, 40, 40, -0.707, -0.707, ink);
}

// 蓄电池组：两节电池（长极板为正、短而粗的为负），节间虚线表示多节串联，旁边标正负号。
void paintBatteryBank(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 30, ink);
    ctx.line(32, 30, 68, 30, ink, 1.1);
    ctx.line(41, 38, 59, 38, ink, 1.8);
    ctx.line(50, 41, 50, 43, ink, 0.8);
    ctx.line(50, 46, 50, 48, ink, 0.8);
    ctx.line(50, 51, 50, 53, ink, 0.8);
    ctx.line(32, 56, 68, 56, ink, 1.1);
    ctx.line(41, 64, 59, 64, ink, 1.8);
    ctx.line(50, 64, 50, 100, ink);
    ctx.line(74, 26, 82, 26, ink, 0.8);
    ctx.line(78, 22, 78, 30, ink, 0.8);
    ctx.line(74, 68, 82, 68, ink, 0.8);
}

// 柴油发电机：发电机圈（圈内 G 和交流正弦），圈下由轴连着一台柴油机（实心机体，上沿三个缸头），
// 与普通发电机（只有圈内 G）一眼分开。
void paintDieselGenerator(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 24, ink);
    ctx.circle(50, 46, 22, ink);
    ctx.arc(50, 40, 9, 40, 290, ink);
    ctx.line(50, 40, 59, 40, ink);
    sineWave(ctx, 42, 56, 16, 3.5, ink);
    ctx.line(50, 68, 50, 76, ink, 1.4);
    ctx.fillRect(34, 76, 32, 14, ink);
    for (int i = 0; i < 3; ++i) {
        ctx.fillRect(37 + 9.0 * i, 72, 6, 4, ink);
    }
}

}  // namespace

void paintStationShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look)
{
    switch (kind) {
    case SymbolKindFuse:
        paintFuse(ctx);
        break;
    case SymbolKindLoadSwitch:
        paintLoadSwitch(ctx);
        break;
    case SymbolKindSplitTransformer:
        paintSplitTransformer(ctx, look);
        break;
    case SymbolKindAutoTransformer:
        paintAutoTransformer(ctx, look);
        break;
    case SymbolKindArcSuppressionCoil:
        paintArcSuppressionCoil(ctx);
        break;
    case SymbolKindGroundingResistor:
        paintGroundingResistor(ctx);
        break;
    case SymbolKindMotor:
        paintMotor(ctx);
        break;
    case SymbolKindLoad:
        paintLoad(ctx);
        break;
    case SymbolKindWaveTrap:
        paintWaveTrap(ctx);
        break;
    case SymbolKindSvc:
        paintSvc(ctx);
        break;
    case SymbolKindCharger:
        paintCharger(ctx);
        break;
    case SymbolKindBatteryBank:
        paintBatteryBank(ctx);
        break;
    case SymbolKindDieselGenerator:
        paintDieselGenerator(ctx);
        break;
    case SymbolKindPcs:
        paintPcs(ctx);
        break;
    default:
        break;
    }
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
