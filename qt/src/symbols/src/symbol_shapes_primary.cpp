#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"

#include <QPointF>
#include <QVector>

#include <cmath>

namespace arp {
namespace symbols {
namespace detail {

namespace {

const qreal kPi = 3.141592653589793;

// 断路器：合位实心方块、分位空心方块，颜色取位置色（合红、分绿）。
void paintBreaker(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    ctx.line(50, 0, 50, 30, ink);
    ctx.line(50, 70, 50, 100, ink);
    const bool solid = ctx.state() == SymbolState::Closed || ctx.state() == SymbolState::Indeterminate;
    if (solid) {
        ctx.fillRect(30, 30, 40, 40, pos);
    }
    ctx.rect(30, 30, 40, 40, pos);
}

// 隔离开关：上端固定触头，下端动触刀。合位刀片竖直，分位刀片斜开。
void paintDisconnector(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    ctx.line(50, 0, 50, 36, ink);
    ctx.line(38, 36, 62, 36, ink);
    ctx.line(50, 71, 50, 100, ink);
    ctx.circle(50, 68, 3, ink);
    if (ctx.state() == SymbolState::Open) {
        ctx.line(50, 68, 76, 40, pos, 1.2);
    } else {
        ctx.line(50, 68, 50, 36, pos, 1.2);
    }
}

// 接地刀闸：刀闸的下端接到接地符号。合位刀片接触上端，即接地。
void paintEarthingSwitch(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    ctx.line(50, 0, 50, 36, ink);
    ctx.line(38, 36, 62, 36, ink);
    ctx.circle(50, 68, 3, ink);
    if (ctx.state() == SymbolState::Open) {
        ctx.line(50, 68, 76, 40, pos, 1.2);
    } else {
        ctx.line(50, 68, 50, 36, pos, 1.2);
    }
    ctx.line(50, 71, 50, 80, ink);
    ctx.line(28, 80, 72, 80, ink);
    ctx.line(36, 86, 64, 86, ink);
    ctx.line(44, 92, 56, 92, ink);
}

// 双绕组变压器：两个相交的圆，上为高压，下为低压。
void paintTransformer2(ShapeContext &ctx, const QColor &ink)
{
    ctx.line(50, 0, 50, 19, ink);
    ctx.circle(50, 38, 19, ink);
    ctx.circle(50, 62, 19, ink);
    ctx.line(50, 81, 50, 100, ink);
}

void paintTransformer3(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 18, ink);
    ctx.circle(50, 34, 16, ink);
    ctx.circle(34, 62, 16, ink);
    ctx.circle(66, 62, 16, ink);
    ctx.line(34, 78, 34, 100, ink);
    ctx.line(66, 78, 66, 100, ink);
}

// 母线：整块实心。额定电压有配色时用电压色，检修与通讯中断时换成状态色。
void paintBusbar(ShapeContext &ctx, double voltageKv)
{
    QColor color = ctx.ink();
    const bool statusOverlay = ctx.state() == SymbolState::Maintenance ||
                               ctx.state() == SymbolState::CommBreak;
    if (!statusOverlay && voltageKv > 0.0 && ui::SymbolColors::hasVoltage(voltageKv)) {
        color = ui::SymbolColors::voltage(voltageKv);
    }
    ctx.fillRect(0, 0, 100, 100, color);
}

// 电流互感器：竖线穿过一个圆。
void paintCurrentTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 100, ink);
    ctx.circle(50, 50, 18, ink);
}

// 电压互感器：竖线旁边两个相切的圆。
void paintVoltageTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 100, ink);
    ctx.circle(38, 40, 12, ink);
    ctx.circle(38, 60, 12, ink);
}

// 接地符号，三道短线，y 为第一道的纵坐标。
void earthSymbol(ShapeContext &ctx, qreal y, const QColor &ink)
{
    ctx.line(36, y, 64, y, ink);
    ctx.line(42, y + 6, 58, y + 6, ink);
    ctx.line(48, y + 12, 52, y + 12, ink);
}

void paintArrester(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 28, ink);
    ctx.rect(36, 28, 28, 28, ink);
    ctx.line(50, 56, 50, 72, ink);
    earthSymbol(ctx, 76, ink);
}

// 电容器：两道平行极板，上下各接一根引线。
void paintCapacitor(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 40, ink);
    ctx.line(28, 40, 72, 40, ink, 1.4);
    ctx.line(28, 52, 72, 52, ink, 1.4);
    ctx.line(50, 52, 50, 100, ink);
}

// 电抗器：四个右凸的半圆叠成线圈。
void paintReactor(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    for (int i = 0; i < 4; ++i) {
        ctx.arc(50, 29 + 14 * i, 7, 90, -180, ink);
    }
    ctx.line(50, 78, 50, 100, ink);
}

// 发电机：圆内一个 G。G 由一段弧和一根横线画成。
void paintGenerator(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 26, ink);
    ctx.circle(50, 50, 24, ink);
    ctx.arc(50, 50, 12, 40, 290, ink);
    ctx.line(50, 50, 62, 50, ink);
    ctx.line(50, 74, 50, 100, ink);
}

// 光伏方阵：一块面板，网格线，左上角两道太阳光。
void paintPhotovoltaic(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 50, ink);
    ctx.line(22, 47, 78, 47, ink);
    ctx.line(50, 22, 50, 72, ink);
    ctx.line(50, 72, 50, 100, ink);
    ctx.line(6, 10, 14, 18, ink);
    ctx.line(4, 24, 14, 24, ink);
}

// 风机：三片叶片和轮毂，下接塔筒。
void paintWind(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const qreal hubX = 50.0;
    const qreal hubY = 38.0;
    const qreal blade = 30.0;
    for (int i = 0; i < 3; ++i) {
        const qreal angle = (-90.0 + 120.0 * i) * kPi / 180.0;
        ctx.line(hubX, hubY, hubX + std::cos(angle) * blade, hubY + std::sin(angle) * blade, ink);
    }
    ctx.fillCircle(hubX, hubY, 3, ink);
    ctx.line(50, 42, 50, 100, ink);
}

// 储能：七道电池极板，长短相间。
void paintStorage(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 18, ink);
    for (int i = 0; i < 7; ++i) {
        const qreal y = 20.0 + 10.0 * i;
        if ((i % 2) == 0) {
            ctx.line(32, y, 68, y, ink);
        } else {
            ctx.line(40, y, 60, y, ink);
        }
    }
    ctx.line(50, 80, 50, 100, ink);
}

// 正弦曲线，用折线逼近。x0 到 x0+width，中心线 y，振幅 amp。
void sineWave(ShapeContext &ctx, qreal x0, qreal y, qreal width, qreal amp, const QColor &color)
{
    QVector<QPointF> points;
    const int steps = 16;
    for (int i = 0; i <= steps; ++i) {
        const qreal t = static_cast<qreal>(i) / static_cast<qreal>(steps);
        points.append(QPointF(x0 + width * t, y + amp * std::sin(t * 2.0 * kPi)));
    }
    ctx.polyline(points, color);
}

// 逆变器：方框内一道正弦，上下各接一根引线。
void paintInverter(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 54, ink);
    sineWave(ctx, 28, 49, 44, 8, ink);
    ctx.line(50, 76, 50, 100, ink);
}

// SVG 无功发生器：方框内正弦，右侧一根双向箭头表示无功调节。
void paintSvg(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(18, 22, 52, 54, ink);
    sineWave(ctx, 24, 49, 34, 8, ink);
    ctx.line(78, 30, 78, 68, ink);
    ctx.line(78, 30, 72, 40, ink);
    ctx.line(78, 30, 84, 40, ink);
    ctx.line(78, 68, 72, 58, ink);
    ctx.line(78, 68, 84, 58, ink);
    ctx.line(50, 76, 50, 100, ink);
}

// 箱变：外框内一台双绕组变压器。
void paintBoxTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 14, ink);
    ctx.rect(16, 14, 68, 72, ink);
    ctx.circle(50, 40, 13, ink);
    ctx.circle(50, 62, 13, ink);
    ctx.line(50, 86, 50, 100, ink);
}

// 汇流箱：外框内三路输入。
void paintCombinerBox(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 24, ink);
    ctx.rect(24, 24, 52, 52, ink);
    ctx.line(34, 36, 66, 36, ink);
    ctx.line(34, 50, 66, 50, ink);
    ctx.line(34, 64, 66, 64, ink);
    ctx.line(50, 76, 50, 100, ink);
}

// 直流屏：方框内一道实线（直）和一道虚线（直流符号）。
void paintDcPanel(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.rect(16, 16, 68, 68, ink);
    ctx.line(50, 0, 50, 16, ink);
    ctx.line(50, 84, 50, 100, ink);
    ctx.line(34, 40, 66, 40, ink);
    ctx.line(34, 56, 42, 56, ink);
    ctx.line(46, 56, 54, 56, ink);
    ctx.line(58, 56, 66, 56, ink);
}

// 馈线：一根竖线，末端箭头表示出线方向。
void paintFeeder(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 100, ink);
    ctx.line(40, 86, 50, 100, ink);
    ctx.line(60, 86, 50, 100, ink);
}

// 网门：一扇双开门，中线分开，两侧门把。
void paintBayDoor(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.rect(18, 10, 64, 80, ink);
    ctx.line(50, 10, 50, 90, ink);
    ctx.fillCircle(34, 50, 2.5, ink);
    ctx.fillCircle(66, 50, 2.5, ink);
}

// 地线：竖线接三道递减的接地横线。
void paintGroundWire(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 34, ink);
    ctx.line(18, 34, 82, 34, ink);
    ctx.line(30, 46, 70, 46, ink);
    ctx.line(42, 58, 58, 58, ink);
}

// 站用变：双绕组变压器加一个低压引出的小方块，表示站用负荷。
void paintStationTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    paintTransformer2(ctx, ink);
    ctx.line(69, 62, 82, 62, ink);
    ctx.rect(82, 57, 10, 10, ink);
}

// 接地变：双绕组变压器，低压中性点接地。
void paintGroundingTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 19, ink);
    ctx.circle(50, 38, 19, ink);
    ctx.circle(50, 62, 19, ink);
    ctx.line(50, 81, 50, 86, ink);
    earthSymbol(ctx, 86, ink);
}

// 有载调压：双绕组变压器加一个斜箭头，表示分接头可调。
void paintOltcTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    paintTransformer2(ctx, ink);
    ctx.line(66, 36, 80, 36, ink);
    ctx.line(80, 36, 80, 18, ink);
    ctx.line(80, 18, 72, 28, ink);
    ctx.line(80, 18, 88, 28, ink);
}

} // namespace

void paintPrimaryShape(ShapeContext &ctx, SymbolKind kind, double voltageKv)
{
    switch (kind) {
    case SymbolKindBreaker:
        paintBreaker(ctx);
        break;
    case SymbolKindDisconnector:
        paintDisconnector(ctx);
        break;
    case SymbolKindEarthingSwitch:
        paintEarthingSwitch(ctx);
        break;
    case SymbolKindTransformer2:
        paintTransformer2(ctx, ctx.ink());
        break;
    case SymbolKindTransformer3:
        paintTransformer3(ctx);
        break;
    case SymbolKindBusbar:
        paintBusbar(ctx, voltageKv);
        break;
    case SymbolKindCurrentTransformer:
        paintCurrentTransformer(ctx);
        break;
    case SymbolKindVoltageTransformer:
        paintVoltageTransformer(ctx);
        break;
    case SymbolKindArrester:
        paintArrester(ctx);
        break;
    case SymbolKindCapacitor:
        paintCapacitor(ctx);
        break;
    case SymbolKindReactor:
        paintReactor(ctx);
        break;
    case SymbolKindGenerator:
        paintGenerator(ctx);
        break;
    case SymbolKindPhotovoltaic:
        paintPhotovoltaic(ctx);
        break;
    case SymbolKindWind:
        paintWind(ctx);
        break;
    case SymbolKindStorage:
        paintStorage(ctx);
        break;
    case SymbolKindInverter:
        paintInverter(ctx);
        break;
    case SymbolKindSvg:
        paintSvg(ctx);
        break;
    case SymbolKindBoxTransformer:
        paintBoxTransformer(ctx);
        break;
    case SymbolKindCombinerBox:
        paintCombinerBox(ctx);
        break;
    case SymbolKindDcPanel:
        paintDcPanel(ctx);
        break;
    case SymbolKindFeeder:
        paintFeeder(ctx);
        break;
    case SymbolKindBayDoor:
        paintBayDoor(ctx);
        break;
    case SymbolKindGroundWire:
        paintGroundWire(ctx);
        break;
    case SymbolKindStationTransformer:
        paintStationTransformer(ctx);
        break;
    case SymbolKindGroundingTransformer:
        paintGroundingTransformer(ctx);
        break;
    case SymbolKindOltcTransformer:
        paintOltcTransformer(ctx);
        break;
    default:
        break;
    }
}

} // namespace detail
} // namespace symbols
} // namespace arp
