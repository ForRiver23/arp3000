#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"

#include <QPainter>
#include <QPointF>
#include <QPolygonF>
#include <QVector>

#include <cmath>

namespace arp {
namespace symbols {
namespace detail {

namespace {

const qreal kPi = 3.141592653589793;

// 手车触头：尖朝外的一道尖角，尖在 (50, tip)，两脚落在 y = foot、x = 50±half。flip 为真时画下端
// （尖朝下，纵坐标按 100 翻过来）。
void handcartTip(ShapeContext &ctx, qreal tip, qreal foot, qreal half, bool flip,
                 const QColor &color, qreal weight)
{
    const qreal t = flip ? 100.0 - tip : tip;
    const qreal f = flip ? 100.0 - foot : foot;
    ctx.cornerPath(QVector<QPointF>() << QPointF(50 - half, f) << QPointF(50, t)
                                      << QPointF(50 + half, f),
                   color, weight);
}

// 断路器：窄高矩形，宽:高约 1:3（docs/ui/sld-style.md 第 4 节）。合、分、不定都是实心，
// 颜色取位置色（合红、分绿、不定品红）；无位置（常态、检修、通讯中断）画空心框。
// 手车开关（GB/T 4728 抽出式断路器，照 NS3000-S V2.01 的手车图元，用户 2026-11-30「NS3000-S 断路器
// 与手车刀闸图元学习」）：本体仍是 1:3 的窄高矩形，上下各一支尖朝外的箭头触头，箭头与本体隔开一段
// （「手车箭头是否过于靠近断路器图元」），颜色同本体的位置色（用户 2026-11-27「颜色需与断路器
// 一致」）。电压色引线只画到最外一道尖角的尖上为止（「需要优化刀闸需示意接线重叠」）：
//  - 合位（及不定、无位置）：一支完整的箭头，同色细杆从本体一直通到尖上，尖上接引线；
//  - 分位两道（「合位单箭头分位双箭头」「双箭头应该有间距」）：内侧动触头一道尖角，同色细杆从本体
//    通到它的尖；外侧柜内静触头一道尖角，尖上接引线；两道平行、中间留出断口，没有线穿过。
void paintBreaker(ShapeContext &ctx, bool handcart)
{
    const QColor ink = ctx.ink();
    const QColor pos = ctx.position();
    // 手车本体短一点（30～70），上下让出箭头杆和尖角的地方；宽:高同断路器 1:3。
    const qreal top = handcart ? 30 : 16;
    const qreal bottom = handcart ? 70 : 84;
    const qreal half = (bottom - top) / 6.0;
    const bool solid = ctx.state() == SymbolState::Closed || ctx.state() == SymbolState::Open ||
                       ctx.state() == SymbolState::Indeterminate;
    if (solid) {
        ctx.fillRect(50 - half, top, half * 2, bottom - top, pos);
    }
    ctx.rect(50 - half, top, half * 2, bottom - top, pos);
    if (!handcart) {
        ctx.line(50, 0, 50, top, ink);
        ctx.line(50, bottom, 50, 100, ink);
        return;
    }
    // 尖角半宽 9：比本体宽约三分之一，读作箭头（NS3000 的比例）。
    const qreal tipHalf = 9.0;
    if (ctx.state() == SymbolState::Open) {
        for (int side = 0; side < 2; ++side) {
            const bool flip = side == 1;
            handcartTip(ctx, 1.0, 10.0, tipHalf, flip, pos, 1.0);
            handcartTip(ctx, 15.0, 24.0, tipHalf, flip, pos, 1.0);
        }
        ctx.line(50, 15, 50, top, pos, 0.8);
        ctx.line(50, bottom, 50, 85, pos, 0.8);
        ctx.line(50, 0, 50, 1, ink);
        ctx.line(50, 99, 50, 100, ink);
        return;
    }
    handcartTip(ctx, 4.0, 15.0, tipHalf, false, pos, 1.0);
    handcartTip(ctx, 4.0, 15.0, tipHalf, true, pos, 1.0);
    ctx.line(50, 4, 50, top, pos, 0.8);
    ctx.line(50, bottom, 50, 96, pos, 0.8);
    ctx.line(50, 0, 50, 4, ink);
    ctx.line(50, 96, 50, 100, ink);
}

}  // namespace

// 刀闸的动触刀：从支点圆的边上起（不穿进空心的支点圆），合位竖直顶到 tipY，分位绕支点斜开约
// 30° 到 (openX, openY)。刀片比引线粗一半（线宽 1.6 倍）：同色时（110kV 朱红引线配合位红刀片）
// 也一眼看得出哪一段是刀片（用户 2026-11-30）。
void paintBlade(ShapeContext &ctx, qreal pivotY, qreal pivotR, qreal tipY, qreal openX,
                qreal openY)
{
    const QColor pos = ctx.position();
    if (ctx.state() == SymbolState::Open) {
        const qreal dx = openX - 50.0;
        const qreal dy = openY - pivotY;
        const qreal len = std::sqrt(dx * dx + dy * dy);
        ctx.line(50 + dx / len * pivotR, pivotY + dy / len * pivotR, openX, openY, pos, 1.6);
    } else {
        ctx.line(50, pivotY - pivotR, 50, tipY, pos, 1.6);
    }
}

namespace {

// 隔离开关：上端固定触头（横杠），下端支点圆和动触刀。合位刀片竖直顶到横杠，分位刀片斜开约 30°。
// 刀片取位置色；引线只到横杠、支点圆的边，不与刀片重叠。横杠到支点圆下沿占 16～84，与断路器本体
// 同高、横杠与本体同宽：以前刀片只占 36～65，缺省 56 时只有 16 像素，挨着 38 像素高的断路器像连线上
// 的一个小点（用户 2026-11-30「刀闸是否考虑拉长更符合审美」）。
void paintDisconnector(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 16, ink);
    ctx.line(38, 16, 62, 16, ink);
    ctx.line(50, 84, 50, 100, ink);
    ctx.circle(50, 81, 3, ink);
    paintBlade(ctx, 81, 3, 16, 82, 25);
}

// 接地刀闸：刀闸的下端接到接地符号。合位刀片接触上端，即接地。刀片同隔离开关拉长（横杠 16），
// 下面留出接地符号的地方。
void paintEarthingSwitch(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 16, ink);
    ctx.line(38, 16, 62, 16, ink);
    ctx.circle(50, 69, 3, ink);
    paintBlade(ctx, 69, 3, 16, 76, 23);
    const QColor earth = ctx.earthInk();
    ctx.line(50, 72, 50, 80, earth);
    ctx.line(28, 80, 72, 80, earth);
    ctx.line(36, 86, 64, 86, earth);
    ctx.line(44, 92, 56, 92, earth);
}

}  // namespace

// 双绕组变压器：两个相交的圆，上为高压、下为低压，各取本侧电压色。
// 绕组接线方式画在绕组圆里、避开两圆相交处（用户 2026-11-17）：Y 是字母 Y 的样子，三根 120° 的线；
// YN 是 Y 往下那根接着引到一长一短两道横线（中性点接地）；Δ 是正三角形。size 是符号外接圆半径。
void paintWinding(ShapeContext &ctx, qreal cx, qreal cy, qreal size, int connection,
                  const QColor &color)
{
    // 绕组符号比圈细一些：符号小，线一粗笔画就挤在一起（放大后看得最明显）；也不能太细，缺省
    // 72 的主变上要约 1.4 像素才看得清（2026-11-30 实机「主变的接线方式丢失」）。
    const qreal thin = 0.7;
    if (connection == WindingY || connection == WindingYn) {
        // 照字母 Y 画：两臂斜向上、一根竖着往下，三根互成 120°。YN 往下那根接着引到接地横线
        // （一长一短），读作「Y 的中性点接地」；以前臂朝下、中性点另往下引，缺省 72 的主变上挤成一团
        // 看不出 Y（2026-11-30 实机）。YN 的 Y 小一点、整体上提，接地横线不碰另一侧的圈。
        const bool earthed = connection == WindingYn;
        const qreal arm = earthed ? size * 0.8 : size;
        const qreal y = earthed ? cy - size * 0.55 : cy - size * 0.25;
        const qreal dx = arm * 0.866;
        const qreal dy = arm * 0.5;
        // 两条上斜的臂一笔画（中性点处尖角相接），竖的一笔从中性点起，三根线连成一体，不留缺口。
        ctx.cornerPath(QVector<QPointF>() << QPointF(cx - dx, y - dy) << QPointF(cx, y)
                                          << QPointF(cx + dx, y - dy),
                       color, thin);
        const qreal stem = earthed ? y + size : y + arm;
        ctx.line(cx, y, cx, stem, color, thin);
        if (earthed) {
            ctx.line(cx - size * 0.5, stem, cx + size * 0.5, stem, color, thin);
            ctx.line(cx - size * 0.22, stem + size * 0.4, cx + size * 0.22, stem + size * 0.4,
                     color, thin);
        }
    } else if (connection == WindingDelta) {
        const qreal dx = size * 0.866;
        const qreal dy = size * 0.5;
        ctx.cornerPath(QVector<QPointF>() << QPointF(cx, cy - size) << QPointF(cx - dx, cy + dy)
                                          << QPointF(cx + dx, cy + dy),
                       color, thin, true);
    }
}

namespace {

void paintTransformer2(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor high = ctx.ink();
    const QColor low = ctx.lowSideInk();
    ctx.line(50, 0, 50, 19, high);
    ctx.circle(50, 38, 19, high);
    ctx.circle(50, 62, 19, low);
    ctx.line(50, 81, 50, 100, low);
    // 符号外接半径 9（圈半径 19 的近一半）：两圈各自不相交的一段只有 24 高，YN 的 Y 顶离圈 2、
    // 接地短横离另一圈 1.5，缺省 72 时符号约 13 像素高，看得出 Y、YN、Δ。
    paintWinding(ctx, 50, 32, 9, look.windings[0], high);
    paintWinding(ctx, 50, 69, 9, look.windings[2], low);
}

void paintTransformer3(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 18, ink);
    ctx.circle(50, 34, 16, ink);
    // 下面两圈的圆心与引线在 35、65：缺省 80 宽时端子落在整数格（28、52）上。
    ctx.circle(35, 62, 16, ink);
    ctx.circle(65, 62, 16, ink);
    ctx.line(35, 78, 35, 100, ink);
    ctx.line(65, 78, 65, 100, ink);
    paintWinding(ctx, 50, 29, 6, look.windings[0], ink);
    paintWinding(ctx, 31, 65, 6, look.windings[1], ink);
    paintWinding(ctx, 69, 65, 6, look.windings[2], ink);
}

// 母线：整块实心。额定电压有配色时用电压色，检修与通讯中断时换成状态色。
void paintBusbar(ShapeContext &ctx, double voltageKv)
{
    QColor color = ctx.ink();
    const bool statusOverlay = ctx.state() == SymbolState::CommBreak;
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

}  // namespace

// 接地符号，三道短线，y 为第一道的纵坐标。接地用白色墨，不跟电压色（ShapeContext::earthInk）。
void earthSymbol(ShapeContext &ctx, qreal y)
{
    const QColor earth = ctx.earthInk();
    ctx.line(36, y, 64, y, earth);
    ctx.line(42, y + 6, 58, y + 6, earth);
    ctx.line(48, y + 12, 52, y + 12, earth);
}

namespace {

void paintArrester(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 28, ink);
    ctx.rect(36, 28, 28, 28, ink);
    ctx.line(50, 56, 50, 72, ink);
    earthSymbol(ctx, 76);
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

}  // namespace

// 实心多边形，顶点用设计坐标。
void fillPolygon(ShapeContext &ctx, const QVector<QPointF> &points, const QColor &color)
{
    QPolygonF polygon;
    for (int i = 0; i < points.size(); ++i) {
        polygon << ctx.p(points.at(i).x(), points.at(i).y());
    }
    QPainter *painter = ctx.painter();
    painter->save();
    painter->setPen(Qt::NoPen);
    painter->setBrush(color);
    painter->drawPolygon(polygon);
    painter->restore();
}

namespace {

// 光伏方阵：一块斜放的组件面板，3×2 的电池片网格，左上角一个太阳和三道光线。
void paintPhotovoltaic(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 36, ink);
    ctx.line(50, 76, 50, 100, ink);
    // 面板四角：上边窄、下边宽，像斜着朝天的组件。
    const QPointF tl(30, 36);
    const QPointF tr(78, 36);
    const QPointF br(86, 76);
    const QPointF bl(22, 76);
    QVector<QPointF> frame;
    frame << tl << tr << br << bl << tl;
    ctx.polyline(frame, ink, 1.1);
    for (int i = 1; i < 3; ++i) {
        const qreal t = i / 3.0;
        ctx.line(tl.x() + (tr.x() - tl.x()) * t, tl.y(), bl.x() + (br.x() - bl.x()) * t, bl.y(), ink, 0.7);
    }
    ctx.line((tl.x() + bl.x()) / 2.0, 56, (tr.x() + br.x()) / 2.0, 56, ink, 0.7);
    ctx.circle(16, 16, 6, ink);
    ctx.line(16, 2, 16, 6, ink, 0.8);
    ctx.line(2, 16, 6, 16, ink, 0.8);
    ctx.line(26, 6, 23, 9, ink, 0.8);
    ctx.line(6, 26, 9, 23, ink, 0.8);
    ctx.line(26, 26, 23, 23, ink, 0.8);
}

// 风机：三片细长叶片（实心）绕轮毂，机舱一小块，下面锥形塔筒立在底座上，底座接引线。
void paintWind(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const qreal hubX = 50.0;
    const qreal hubY = 30.0;
    const qreal blade = 28.0;
    for (int i = 0; i < 3; ++i) {
        const qreal a = (-90.0 + 120.0 * i) * kPi / 180.0;
        const qreal n = a + kPi / 2.0;
        // 叶片：根部宽、尖部尖，前缘略鼓。
        QVector<QPointF> shape;
        shape << QPointF(hubX + std::cos(n) * 3.0, hubY + std::sin(n) * 3.0)
              << QPointF(hubX + std::cos(a) * blade * 0.45 + std::cos(n) * 4.0,
                         hubY + std::sin(a) * blade * 0.45 + std::sin(n) * 4.0)
              << QPointF(hubX + std::cos(a) * blade, hubY + std::sin(a) * blade)
              << QPointF(hubX - std::cos(n) * 2.0 + std::cos(a) * blade * 0.3,
                         hubY - std::sin(n) * 2.0 + std::sin(a) * blade * 0.3)
              << QPointF(hubX - std::cos(n) * 2.0, hubY - std::sin(n) * 2.0);
        fillPolygon(ctx, shape, ink);
    }
    ctx.fillCircle(hubX, hubY, 4.5, ink);
    // 塔筒：上窄下宽。
    ctx.line(48, 35, 45, 86, ink);
    ctx.line(52, 35, 55, 86, ink);
    ctx.line(36, 86, 64, 86, ink, 1.2);
    ctx.line(50, 86, 50, 100, ink);
}

// 储能：竖放的电池，顶上正极帽，里面三格电量（实心），旁边正负号。
void paintStorage(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 16, ink);
    ctx.fillRect(41, 16, 18, 6, ink);
    ctx.rect(30, 22, 40, 62, ink, 1.1);
    for (int i = 0; i < 3; ++i) {
        ctx.fillRect(36, 30 + 17.0 * i, 28, 11, ink);
    }
    ctx.line(76, 28, 84, 28, ink, 0.8);
    ctx.line(80, 24, 80, 32, ink, 0.8);
    ctx.line(76, 78, 84, 78, ink, 0.8);
    ctx.line(50, 84, 50, 100, ink);
}

}  // namespace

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

namespace {

// 逆变器（直流变交流，GB/T 4728 变流器的画法）：方框，一条对角线分开，左上直流（一道实线、
// 一道虚线），右下交流（一道正弦）。
void paintInverter(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 56, ink, 1.1);
    ctx.line(22, 78, 78, 22, ink, 0.8);
    ctx.line(30, 34, 46, 34, ink);
    for (int i = 0; i < 3; ++i) {
        ctx.line(30 + 6.0 * i, 40, 33 + 6.0 * i, 40, ink);
    }
    sineWave(ctx, 54, 64, 18, 5, ink);
    ctx.line(50, 78, 50, 100, ink);
}

// SVG 静止无功发生器：变流器方框，左上交流（正弦），右下一个上下双向箭头表示无功的发出与吸收。
void paintSvg(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 22, ink);
    ctx.rect(22, 22, 56, 56, ink, 1.1);
    ctx.line(22, 78, 78, 22, ink, 0.8);
    sineWave(ctx, 28, 36, 18, 5, ink);
    ctx.line(64, 50, 64, 72, ink);
    QVector<QPointF> up;
    up << QPointF(58, 56) << QPointF(64, 48) << QPointF(70, 56);
    fillPolygon(ctx, up, ink);
    QVector<QPointF> down;
    down << QPointF(58, 66) << QPointF(64, 74) << QPointF(70, 66);
    fillPolygon(ctx, down, ink);
    ctx.line(50, 78, 50, 100, ink);
}

// 箱变：带人字顶的箱体，里面一台双绕组变压器，高压圈取本侧电压色，低压圈取低压侧电压色。
void paintBoxTransformer(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    const QColor low = ctx.lowSideInk();
    ctx.line(50, 0, 50, 10, ink);
    QVector<QPointF> roof;
    roof << QPointF(14, 26) << QPointF(50, 10) << QPointF(86, 26);
    ctx.polyline(roof, ink, 1.1);
    ctx.rect(18, 26, 64, 62, ink, 1.1);
    ctx.line(50, 26, 50, 32, ink);
    ctx.circle(50, 45, 12, ink);
    ctx.circle(50, 63, 12, low);
    ctx.line(50, 75, 50, 88, low);
    ctx.line(50, 88, 50, 100, low);
}

// 汇流箱：箱体里三路组串，各串一个熔断器，汇到一根母线后引出。
void paintCombinerBox(ShapeContext &ctx)
{
    const QColor ink = ctx.ink();
    ctx.line(50, 0, 50, 20, ink);
    ctx.rect(20, 20, 60, 60, ink, 1.1);
    const qreal xs[] = {32, 50, 68};
    for (int i = 0; i < 3; ++i) {
        ctx.line(xs[i], 20, xs[i], 30, ink);
        ctx.rect(xs[i] - 4, 30, 8, 14, ink, 0.8);
        ctx.line(xs[i], 44, xs[i], 58, ink);
    }
    ctx.line(32, 58, 68, 58, ink, 1.4);
    ctx.line(50, 58, 50, 100, ink);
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
    const QColor earth = ctx.earthInk();
    ctx.line(50, 0, 50, 34, ink);
    ctx.line(18, 34, 82, 34, earth);
    ctx.line(30, 46, 70, 46, earth);
    ctx.line(42, 58, 58, 58, earth);
}

// 站用变：双绕组变压器加一个低压引出的小方块，表示站用负荷。
void paintStationTransformer(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor low = ctx.lowSideInk();
    paintTransformer2(ctx, look);
    ctx.line(69, 62, 82, 62, low);
    ctx.rect(82, 57, 10, 10, low);
}

// 接地变：双绕组变压器，低压中性点接地。
void paintGroundingTransformer(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor high = ctx.ink();
    const QColor low = ctx.lowSideInk();
    ctx.line(50, 0, 50, 19, high);
    ctx.circle(50, 38, 19, high);
    ctx.circle(50, 62, 19, low);
    ctx.line(50, 81, 50, 86, low);
    earthSymbol(ctx, 86);
    paintWinding(ctx, 50, 32, 9, look.windings[0], high);
    paintWinding(ctx, 50, 68, 8, look.windings[2], low);
}

// 有载调压：双绕组变压器加一个斜箭头，表示分接头可调。
void paintOltcTransformer(ShapeContext &ctx, const SymbolLook &look)
{
    const QColor ink = ctx.ink();
    paintTransformer2(ctx, look);
    // 引线和箭杆一笔画，箭头一笔画：拐角和箭尖都尖角相接，箭杆的平头藏在箭尖里。引线从高压圈
    // 的线心上起（圆心 (50,38)、半径 19，y=36 处 x=50+√(19²-2²)），不在圈里露出线头。
    const qreal start = 50.0 + std::sqrt(19.0 * 19.0 - 2.0 * 2.0);
    ctx.cornerPath(QVector<QPointF>() << QPointF(start, 36) << QPointF(80, 36) << QPointF(80, 18),
                   ink);
    ctx.cornerPath(QVector<QPointF>() << QPointF(72, 28) << QPointF(80, 18) << QPointF(88, 28), ink);
}

} // namespace

void paintPrimaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look)
{
    switch (kind) {
    case SymbolKindBreaker:
        paintBreaker(ctx, look.handcart);
        break;
    case SymbolKindHandcart:
        paintBreaker(ctx, true);
        break;
    case SymbolKindDisconnector:
        paintDisconnector(ctx);
        break;
    case SymbolKindEarthingSwitch:
        paintEarthingSwitch(ctx);
        break;
    case SymbolKindTransformer2:
        paintTransformer2(ctx, look);
        break;
    case SymbolKindTransformer3:
        paintTransformer3(ctx, look);
        break;
    case SymbolKindBusbar:
        paintBusbar(ctx, look.voltageKv);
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
        paintStationTransformer(ctx, look);
        break;
    case SymbolKindGroundingTransformer:
        paintGroundingTransformer(ctx, look);
        break;
    case SymbolKindOltcTransformer:
        paintOltcTransformer(ctx, look);
        break;
    default:
        paintStationShape(ctx, kind, look);
        break;
    }
}

} // namespace detail
} // namespace symbols
} // namespace arp
