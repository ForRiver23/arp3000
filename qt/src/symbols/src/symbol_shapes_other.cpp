#include "symbol_shapes.h"

#include "arp/ui/curve_colors.h"
#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"

#include <QDateTime>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QVector>

namespace arp {
namespace symbols {
namespace detail {

/*
 * 曲线统计、二次和运行状态图元（docs/ui/sld-style.md 第 8 节、用户 2026-11-17 的重画要求）。
 * 圆形和按钮都按实际矩形取正方形画，不随图元拉伸变成椭圆。光字牌、压板不铺底色：
 * 运行时策略的背景色画在图形下面，铺了底就看不见了。
 */

namespace {

QPen roundPen(const QColor &color, qreal width)
{
    QPen pen(color, width);
    pen.setCapStyle(Qt::RoundCap);
    pen.setJoinStyle(Qt::RoundJoin);
    return pen;
}

// rect 里居中、宽高比为 aspect 的最大矩形。
QRectF fitAspect(const QRectF &rect, qreal aspect)
{
    QRectF out = rect;
    if (rect.width() > rect.height() * aspect) {
        out.setWidth(rect.height() * aspect);
    } else {
        out.setHeight(rect.width() / aspect);
    }
    out.moveCenter(rect.center());
    return out;
}

// 图面上的一点：fx、fy 是图面内的比例（0 到 1，y 向下）。
QPointF at(const QRectF &r, qreal fx, qreal fy)
{
    return QPointF(r.left() + r.width() * fx, r.top() + r.height() * fy);
}

// ---- 曲线统计 ----

/* 曲线图面：白底圆角框、浅灰网格、左轴下轴；够高时顶上画标题条和图例。返回绘图区。 */
QRectF drawChartFace(ShapeContext &ctx, int seriesCount)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const qreal radius = qMin(r.width(), r.height()) * 0.06;
    p->setPen(roundPen(ui::SymbolColors::bezel(ctx.onDark()), w * 0.8));
    p->setBrush(ui::SymbolColors::chartFace());
    p->drawRoundedRect(r.adjusted(w * 0.4, w * 0.4, -w * 0.4, -w * 0.4), radius, radius);

    const bool header = r.height() >= 60.0;
    const QRectF plot(r.left() + r.width() * 0.16, r.top() + r.height() * (header ? 0.28 : 0.12),
                      r.width() * 0.76, r.height() * (header ? 0.58 : 0.74));
    const QColor axis = ui::SymbolColors::bezel(false);
    if (header) {
        // 标题条：一段居中的深灰短条代表标题；下面一行是图例的色块和名称短条。
        p->setPen(Qt::NoPen);
        p->setBrush(axis);
        p->drawRoundedRect(QRectF(at(r, 0.36, 0.07), at(r, 0.64, 0.12)), w * 0.4, w * 0.4);
        for (int i = 0; i < seriesCount; ++i) {
            const qreal x = 0.30 + 0.22 * i;
            p->setBrush(ui::CurveColors::color(i == 0 ? 1 : i - 1));
            p->drawRect(QRectF(at(r, x, 0.16), at(r, x + 0.04, 0.21)));
            p->setBrush(ui::SymbolColors::chartGrid());
            p->drawRect(QRectF(at(r, x + 0.06, 0.17), at(r, x + 0.16, 0.20)));
        }
    }
    p->setPen(QPen(ui::SymbolColors::chartGrid(), qMax<qreal>(1.0, w * 0.45)));
    for (int i = 1; i <= 4; ++i) {
        const qreal fx = plot.left() + plot.width() * i / 5.0;
        p->drawLine(QPointF(fx, plot.top()), QPointF(fx, plot.bottom()));
        const qreal fy = plot.top() + plot.height() * (i - 1) / 4.0;
        p->drawLine(QPointF(plot.left(), fy), QPointF(plot.right(), fy));
    }
    // 纵轴刻度字的位置画成短灰条，图元上不写字。
    p->setPen(Qt::NoPen);
    p->setBrush(ui::SymbolColors::chartGrid());
    for (int i = 0; i < 4 && r.height() >= 40.0; ++i) {
        const qreal fy = plot.top() + plot.height() * i / 4.0;
        p->drawRect(QRectF(QPointF(r.left() + r.width() * 0.05, fy - w * 0.35),
                           QPointF(plot.left() - r.width() * 0.03, fy + w * 0.35)));
    }
    p->setPen(roundPen(axis, w * 0.8));
    p->drawLine(plot.topLeft(), plot.bottomLeft());
    p->drawLine(plot.bottomLeft(), plot.bottomRight());
    return plot;
}

// 两条示意曲线的纵坐标（绘图区比例，0 在上）。画成示意，不对应任何数据。
const qreal kSeriesA[] = {0.62, 0.38, 0.50, 0.22, 0.34, 0.18, 0.30, 0.26};
const qreal kSeriesB[] = {0.82, 0.76, 0.80, 0.68, 0.72, 0.62, 0.66, 0.64};
const int kSeriesPoints = 8;

QVector<QPointF> seriesPoints(const QRectF &plot, const qreal *ys, qreal span)
{
    QVector<QPointF> points;
    for (int i = 0; i < kSeriesPoints; ++i) {
        points.append(at(plot, span * i / (kSeriesPoints - 1), ys[i]));
    }
    return points;
}

/* 实时曲线：两条曲线停在绘图区的八成处，第一条末端一个实心点表示「正在走」，右边留着走纸的空。 */
void paintRealtimeCurve(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF plot = drawChartFace(ctx, 2);
    const QVector<QPointF> a = seriesPoints(plot, kSeriesA, 0.8);
    const QVector<QPointF> b = seriesPoints(plot, kSeriesB, 0.8);
    p->setBrush(Qt::NoBrush);
    p->setPen(roundPen(ui::CurveColors::color(0), w * 0.9));
    p->drawPolyline(b);
    p->setPen(roundPen(ui::CurveColors::color(1), w * 1.1));
    p->drawPolyline(a);
    p->setPen(Qt::NoPen);
    p->setBrush(ui::CurveColors::color(1));
    p->drawEllipse(a.last(), w * 1.6, w * 1.6);
}

/* 历史曲线：曲线铺满整个时段，采样点画小方块，一条虚线游标和横轴时间刻度表示「回看」。 */
void paintHistCurve(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF plot = drawChartFace(ctx, 2);
    const QVector<QPointF> a = seriesPoints(plot, kSeriesA, 1.0);
    const QVector<QPointF> b = seriesPoints(plot, kSeriesB, 1.0);
    p->setBrush(Qt::NoBrush);
    p->setPen(roundPen(ui::CurveColors::color(0), w * 0.9));
    p->drawPolyline(b);
    p->setPen(roundPen(ui::CurveColors::color(1), w * 1.1));
    p->drawPolyline(a);
    p->setPen(Qt::NoPen);
    p->setBrush(ui::CurveColors::color(1));
    const qreal half = w * 1.1;
    for (int i = 0; i < a.size(); ++i) {
        p->drawRect(QRectF(a.at(i).x() - half, a.at(i).y() - half, half * 2.0, half * 2.0));
    }
    QPen cursor(ui::SymbolColors::bezel(false), qMax<qreal>(1.0, w * 0.6), Qt::DashLine);
    p->setPen(cursor);
    const qreal cx = plot.left() + plot.width() * 0.64;
    p->drawLine(QPointF(cx, plot.top()), QPointF(cx, plot.bottom()));
    p->setPen(roundPen(ui::SymbolColors::bezel(false), w * 0.7));
    for (int i = 0; i <= 4; ++i) {
        const qreal tx = plot.left() + plot.width() * i / 4.0;
        p->drawLine(QPointF(tx, plot.bottom()), QPointF(tx, plot.bottom() + w * 1.4));
    }
}

/* 统计图：四根柱子（最大、最小、平均、累计的示意）各用一种曲线色，一条虚线是平均线。 */
void paintStatChart(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF plot = drawChartFace(ctx, 0);
    const qreal heights[] = {0.78, 0.46, 0.62, 0.90};
    const qreal slot = plot.width() / 4.0;
    p->setPen(Qt::NoPen);
    for (int i = 0; i < 4; ++i) {
        const qreal h = plot.height() * heights[i];
        p->setBrush(ui::CurveColors::color(i));
        p->drawRect(QRectF(plot.left() + slot * i + slot * 0.2, plot.bottom() - h, slot * 0.6, h));
    }
    QPen average(ui::SymbolColors::bezel(false), qMax<qreal>(1.0, w * 0.7), Qt::DashLine);
    p->setPen(average);
    const qreal ay = plot.bottom() - plot.height() * 0.69;
    p->drawLine(QPointF(plot.left(), ay), QPointF(plot.right(), ay));
}

// ---- 二次 ----

/* 光字牌：厚边框加内框的灯箱，四角螺钉，中间两行字位。不铺底，亮灭由背景决策的底色表示。 */
void paintAnnunciatorPanel(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const QColor ink = ctx.ink();
    const qreal inset = w * 0.9;
    const QRectF outer = r.adjusted(inset, inset, -inset, -inset);
    p->setBrush(Qt::NoBrush);
    p->setPen(roundPen(ink, w * 1.6));
    p->drawRoundedRect(outer, w * 1.2, w * 1.2);
    const qreal pad = qMin(r.width(), r.height()) * 0.16;
    const QRectF inner = outer.adjusted(pad, pad, -pad, -pad);
    p->setPen(roundPen(ink, w * 0.7));
    p->drawRect(inner);
    p->setPen(Qt::NoPen);
    p->setBrush(ink);
    const qreal screw = pad * 0.22;
    const QPointF corners[] = {outer.topLeft() + QPointF(pad / 2.0, pad / 2.0),
                               outer.topRight() + QPointF(-pad / 2.0, pad / 2.0),
                               outer.bottomLeft() + QPointF(pad / 2.0, -pad / 2.0),
                               outer.bottomRight() + QPointF(-pad / 2.0, -pad / 2.0)};
    for (int i = 0; i < 4; ++i) {
        p->drawEllipse(corners[i], screw, screw);
    }
    p->setPen(roundPen(ink, w * 1.2));
    p->drawLine(at(inner, 0.18, 0.34), at(inner, 0.82, 0.34));
    p->drawLine(at(inner, 0.28, 0.66), at(inner, 0.72, 0.66));
}

/* 信号灯：灯圈加灯罩，左上一道高光。动作（合）红、复归（分）绿，未接数据时按正常画绿
 * （sld-style 第 8 节）。 */
void paintSignalLamp(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF box = fitAspect(ctx.rect(), 1.0);
    QColor dome = ctx.position();
    if (ctx.state() == SymbolState::Normal || ctx.state() == SymbolState::Maintenance) {
        dome = ui::SymbolColors::open();
    }
    const qreal ring = box.width() * 0.08;
    p->setPen(roundPen(ui::SymbolColors::bezel(ctx.onDark()), ring));
    p->setBrush(Qt::NoBrush);
    p->drawEllipse(box.adjusted(ring / 2.0, ring / 2.0, -ring / 2.0, -ring / 2.0));
    const QRectF lens = box.adjusted(ring * 1.6, ring * 1.6, -ring * 1.6, -ring * 1.6);
    p->setPen(roundPen(ctx.ink(), w * 0.6));
    p->setBrush(dome);
    p->drawEllipse(lens);
    QColor glare = ui::SymbolColors::chartFace();
    glare.setAlpha(150);
    p->setPen(roundPen(glare, lens.width() * 0.07));
    p->setBrush(Qt::NoBrush);
    const QRectF arc = lens.adjusted(lens.width() * 0.18, lens.height() * 0.18, -lens.width() * 0.18,
                                     -lens.height() * 0.18);
    p->drawArc(arc, 100 * 16, 70 * 16);
}

/* 压板的接线柱：铜色圆柱头加一字槽。 */
void drawPost(QPainter *p, const QPointF &c, qreal radius, const QColor &ink, qreal w)
{
    p->setPen(roundPen(ink, w * 0.6));
    p->setBrush(ui::SymbolColors::brass());
    p->drawEllipse(c, radius, radius);
    p->setPen(roundPen(ink, w * 0.6));
    p->drawLine(c + QPointF(-radius * 0.55, radius * 0.55), c + QPointF(radius * 0.55, -radius * 0.55));
}

/* 压板（投入退出、软压板、硬压板）：两个接线柱，一根连片。投入（合）连片接通两柱、红色；
 * 退出（分）连片绕左柱抬起、绿色；不定品红；未接数据时按投入画墨色。
 * plate：画底板外框，dashed 为真时虚线（软压板）。 */
void paintStrapShape(ShapeContext &ctx, bool plate, bool dashed)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const QColor ink = ctx.ink();
    if (plate) {
        QPen edge = roundPen(ink, w * 0.9);
        if (dashed) {
            edge.setStyle(Qt::DashLine);
        }
        p->setPen(edge);
        p->setBrush(Qt::NoBrush);
        const qreal inset = w * 0.6;
        p->drawRoundedRect(r.adjusted(inset, inset, -inset, -inset), r.height() * 0.18,
                           r.height() * 0.18);
    }
    const qreal radius = qMin(r.height() * 0.17, r.width() * 0.1);
    const QPointF left = at(r, 0.22, 0.58);
    const QPointF right = at(r, 0.78, 0.58);
    const qreal length = right.x() - left.x();
    qreal angle = 0.0;
    if (ctx.state() == SymbolState::Open) {
        angle = -28.0;
    } else if (ctx.state() == SymbolState::Indeterminate) {
        angle = -13.0;
    }
    // 连片：圆头长条，一头套在左柱上，绕左柱转。
    p->save();
    p->translate(left);
    p->rotate(angle);
    const qreal thick = radius * 1.25;
    p->setPen(roundPen(ink, w * 0.5));
    p->setBrush(ctx.position());
    p->drawRoundedRect(QRectF(-thick * 0.8, -thick / 2.0, length + thick * 1.6, thick), thick / 2.0,
                       thick / 2.0);
    p->restore();
    drawPost(p, left, radius, ink, w);
    drawPost(p, right, radius, ink, w);
}

// ---- 运行状态 ----

/* 五防：挂锁。合为闭锁（锁梁扣进锁体、红），分为解锁（锁梁抬起转开、绿），不定品红；
 * 未接数据时按闭锁画墨色。锁体上一个钥匙孔。 */
void paintInterlock(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF box = fitAspect(ctx.rect(), 0.9);
    const QColor ink = ctx.ink();
    const QRectF body(at(box, 0.12, 0.46), at(box, 0.88, 0.94));
    const bool open = ctx.state() == SymbolState::Open;
    // 锁梁：倒 U 形，两脚插进锁体；解锁时整根抬高，右脚离开锁体。
    const qreal lift = open ? box.height() * 0.12 : 0.0;
    const QRectF shackle(at(box, 0.26, 0.08), at(box, 0.74, 0.62));
    QPainterPath path;
    path.moveTo(shackle.left(), body.top() + box.height() * 0.04 - lift);
    path.lineTo(shackle.left(), shackle.top() + shackle.width() / 2.0 - lift);
    path.arcTo(QRectF(shackle.left(), shackle.top() - lift, shackle.width(), shackle.width()), 180.0,
               -180.0);
    path.lineTo(shackle.right(), open ? body.top() - box.height() * 0.08 - lift
                                      : body.top() + box.height() * 0.04);
    p->setBrush(Qt::NoBrush);
    p->setPen(roundPen(ink, box.width() * 0.11));
    p->drawPath(path);
    p->setPen(roundPen(ink, w * 0.7));
    p->setBrush(ctx.position());
    p->drawRoundedRect(body, body.width() * 0.12, body.width() * 0.12);
    const QColor hole = ui::SymbolColors::ink(!ctx.onDark());
    p->setPen(Qt::NoPen);
    p->setBrush(hole);
    const QPointF keyhole = at(body, 0.5, 0.42);
    const qreal kr = body.width() * 0.09;
    p->drawEllipse(keyhole, kr, kr);
    QPolygonF slot;
    slot << keyhole + QPointF(-kr * 0.55, 0.0) << keyhole + QPointF(kr * 0.55, 0.0)
         << keyhole + QPointF(kr * 0.8, body.height() * 0.32)
         << keyhole + QPointF(-kr * 0.8, body.height() * 0.32);
    p->drawPolygon(slot);
}

/* 时间：黑底数码管，亮段绿、暗段深绿，显示 yy-MM-dd HH:mm:ss。look.text 空时画当前时间。 */
void paintClock(ShapeContext &ctx, const SymbolLook &look)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    p->setPen(roundPen(ui::SymbolColors::bezel(ctx.onDark()), w * 0.6));
    p->setBrush(ui::SymbolColors::ledFace());
    p->drawRoundedRect(r.adjusted(w * 0.3, w * 0.3, -w * 0.3, -w * 0.3), w * 1.2, w * 1.2);
    const QString text = look.text.isEmpty()
                             ? QDateTime::currentDateTime().toString(QStringLiteral("yy-MM-dd HH:mm:ss"))
                             : look.text;
    const qreal pad = r.height() * 0.18;
    drawSevenSegment(p, r.adjusted(pad, pad, -pad, -pad), text, ui::SymbolColors::ledOn(),
                     ui::SymbolColors::ledOff());
}

}  // namespace

void paintCurveShape(ShapeContext &ctx, SymbolKind kind)
{
    ctx.painter()->save();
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
    ctx.painter()->restore();
}

void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind)
{
    ctx.painter()->save();
    switch (kind) {
    case SymbolKindAnnunciatorPanel:
        paintAnnunciatorPanel(ctx);
        break;
    case SymbolKindSignalLamp:
        paintSignalLamp(ctx);
        break;
    case SymbolKindSoftStrap:
        paintStrapShape(ctx, true, true);
        break;
    case SymbolKindHardStrap:
        paintStrapShape(ctx, true, false);
        break;
    default:
        break;
    }
    ctx.painter()->restore();
}

void paintStatusShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look)
{
    ctx.painter()->save();
    switch (kind) {
    case SymbolKindInterlock:
        paintInterlock(ctx);
        break;
    case SymbolKindInOut:
        paintStrapShape(ctx, false, false);
        break;
    case SymbolKindClock:
        paintClock(ctx, look);
        break;
    default:
        break;
    }
    ctx.painter()->restore();
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
