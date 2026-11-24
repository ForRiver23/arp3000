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

/* 信号灯、光字牌的灯面「红绿黄白」（用户 2026-11-17）：动作（合）红、正常（分或未接数据）绿、
 * 检修黄、通讯中断白；不定品红（黄色已是检修色）。 */
QColor faceColor(SymbolState state)
{
    switch (state) {
    case SymbolState::Closed:
        return ui::SymbolColors::closed();
    case SymbolState::Indeterminate:
        return ui::SymbolColors::indeterminate();
    case SymbolState::Maintenance:
        return ui::SymbolColors::maintenanceTag();
    case SymbolState::CommBreak:
        return ui::SymbolColors::interruptedBlock();
    case SymbolState::Open:
    case SymbolState::Normal:
        break;
    }
    return ui::SymbolColors::open();
}

/* 光字牌（用户 2026-11-17 给的 NS3000 截图）：浅灰粗边框的牌子，牌面按「红绿黄白」（faceColor）；
 * 牌面上的字是关联遥信的描述，由名称标注写在牌子正中。 */
void paintAnnunciatorPanel(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const qreal frame = qMax<qreal>(2.0, qMin(r.width(), r.height()) * 0.1);
    p->setPen(roundPen(ui::SymbolColors::ink(false), w * 0.5));
    p->setBrush(ui::SymbolColors::panel(false));
    p->drawRect(r.adjusted(w * 0.25, w * 0.25, -w * 0.25, -w * 0.25));
    const QColor face = faceColor(ctx.state());
    p->setPen(roundPen(ui::SymbolColors::bezel(false), w * 0.6));
    p->setBrush(face);
    p->drawRect(r.adjusted(frame, frame, -frame, -frame));
}

/* 信号灯：灯圈加灯罩，左上一道高光。灯面按「红绿黄白」（faceColor，sld-style 第 8 节）。 */
void paintSignalLamp(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const qreal w = ctx.weight();
    const QRectF box = fitAspect(ctx.rect(), 1.0);
    const QColor dome = faceColor(ctx.state());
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

/* 硬压板（用户 2026-11-17 给的 NS3000 示例）：竖着的胶囊形连接片，上下两道深色横纹是两头的螺钉。
 * 合（投入）时连接片竖直接通上下两个接线柱，红色；分（退出）时绕下端螺钉向左摆开约 35°、绿色，
 * 上面露出空着的接线柱；不定品红，摆开一半。未接数据时按投入画墨色。 */
void paintHardStrap(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const QColor ink = ctx.ink();
    const qreal width = qMin(r.width() * 0.46, r.height() * 0.3);
    const qreal length = r.height() * 0.84;
    const QPointF pivot(r.center().x(), r.center().y() + length / 2.0 - width / 2.0);
    const QPointF top(r.center().x(), r.center().y() - length / 2.0 + width / 2.0);
    qreal angle = 0.0;
    if (ctx.state() == SymbolState::Open) {
        angle = -35.0;
    } else if (ctx.state() == SymbolState::Indeterminate) {
        angle = -17.0;
    }
    if (angle != 0.0) {
        // 摆开后上面的接线柱空着：一个空心小圆。
        p->setPen(roundPen(ink, w * 0.8));
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(top, width * 0.28, width * 0.28);
    }
    p->save();
    p->translate(pivot);
    p->rotate(angle);
    const QRectF body(-width / 2.0, -(length - width / 2.0), width, length);
    p->setPen(roundPen(ink, w * 0.6));
    p->setBrush(ctx.position());
    p->drawRoundedRect(body, width / 2.0, width / 2.0);
    p->setPen(roundPen(ui::SymbolColors::ledFace(), qMax<qreal>(1.0, width * 0.16)));
    const qreal band = width * 0.32;
    p->drawLine(QPointF(-band, -(length - width)), QPointF(band, -(length - width)));
    p->drawLine(QPointF(-band, 0.0), QPointF(band, 0.0));
    p->restore();
}

/* 软压板（用户 2026-11-17 给的 NS3000 示例）：横着的哑铃，两头两个圆盘，中间一根粗连杆。合（投入）时
 * 连杆接通、红色；分（退出）时连杆从中间断开、绿色；不定品红，连杆画虚线。未接数据时按投入画墨色。 */
void paintSoftStrap(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const QColor color = ctx.position();
    const qreal radius = qMin(r.height() * 0.36, r.width() * 0.2);
    const QPointF left(r.left() + r.width() * 0.08 + radius, r.center().y());
    const QPointF right(r.right() - r.width() * 0.08 - radius, r.center().y());
    const qreal bar = radius * 0.9;
    p->setPen(Qt::NoPen);
    p->setBrush(color);
    p->drawEllipse(left, radius, radius);
    p->drawEllipse(right, radius, radius);
    if (ctx.state() == SymbolState::Open) {
        const qreal gap = (right.x() - left.x()) * 0.18;
        p->drawRect(QRectF(QPointF(left.x(), left.y() - bar / 2.0), QPointF(r.center().x() - gap, left.y() + bar / 2.0)));
        p->drawRect(QRectF(QPointF(r.center().x() + gap, left.y() - bar / 2.0), QPointF(right.x(), left.y() + bar / 2.0)));
    } else if (ctx.state() == SymbolState::Indeterminate) {
        QPen dashed(color, bar, Qt::DashLine, Qt::FlatCap);
        p->setPen(dashed);
        p->drawLine(left, right);
    } else {
        p->drawRect(QRectF(QPointF(left.x(), left.y() - bar / 2.0), QPointF(right.x(), left.y() + bar / 2.0)));
    }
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

void paintTableShape(ShapeContext &ctx, SymbolKind kind)
{
    // 用户 2026-11-23「设置一个表格元件用于遥测 遥信显示」：图元库里是一张带表头的小表。
    // 遥测表格三列（描述、实时值、单位），值格里一段绿条；遥信表格两列（描述、信号灯），
    // 灯合红分绿。
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    p->save();
    const QRectF face = r.adjusted(w * 0.4, w * 0.4, -w * 0.4, -w * 0.4);
    p->setPen(roundPen(ui::SymbolColors::bezel(ctx.onDark()), w * 0.8));
    p->setBrush(ui::SymbolColors::chartFace());
    p->drawRect(face);
    const int rows = 4;
    const qreal rowH = face.height() / (rows + 1);
    const bool telemetry = kind == SymbolKindTelemetryTable;
    const qreal splits[] = {0.0, telemetry ? 0.52 : 0.66, telemetry ? 0.80 : 1.0, 1.0};
    const int columns = telemetry ? 3 : 2;
    p->setPen(Qt::NoPen);
    p->setBrush(ui::SymbolColors::bezel(false));
    p->drawRect(QRectF(face.left(), face.top(), face.width(), rowH));
    // 表头里的字画成浅色短条，图元库小图上不写字。
    p->setBrush(ui::SymbolColors::chartFace());
    for (int c = 0; c < columns; ++c) {
        const qreal left = face.left() + face.width() * splits[c];
        const qreal width = face.width() * (splits[c + 1] - splits[c]);
        p->drawRect(
            QRectF(left + width * 0.22, face.top() + rowH * 0.38, width * 0.56, rowH * 0.24));
    }
    p->setPen(QPen(ui::SymbolColors::chartGrid(), qMax<qreal>(1.0, w * 0.45)));
    for (int i = 2; i <= rows; ++i) {
        const qreal y = face.top() + rowH * i;
        p->drawLine(QPointF(face.left(), y), QPointF(face.right(), y));
    }
    for (int c = 1; c < columns; ++c) {
        const qreal x = face.left() + face.width() * splits[c];
        p->drawLine(QPointF(x, face.top() + rowH), QPointF(x, face.bottom()));
    }
    p->setPen(Qt::NoPen);
    for (int i = 0; i < rows; ++i) {
        const qreal top = face.top() + rowH * (i + 1);
        p->setBrush(ui::SymbolColors::chartGrid().darker(140));
        p->drawRect(QRectF(face.left() + face.width() * 0.06, top + rowH * 0.38,
                           face.width() * (splits[1] - 0.12), rowH * 0.24));
        if (telemetry) {
            p->setBrush(ui::SymbolColors::open().darker(115));
            p->drawRect(QRectF(face.left() + face.width() * (splits[1] + 0.05), top + rowH * 0.34,
                               face.width() * 0.18, rowH * 0.32));
        } else {
            const qreal lamp = qMin(rowH * 0.62, face.width() * 0.2);
            const QPointF centre(face.left() + face.width() * (splits[1] + splits[2]) / 2.0,
                                 top + rowH / 2.0);
            p->setBrush(i % 2 == 0 ? ui::SymbolColors::closed() : ui::SymbolColors::open());
            p->drawEllipse(centre, lamp / 2.0, lamp / 2.0);
        }
    }
    p->setPen(roundPen(ui::SymbolColors::bezel(false), w * 0.6));
    p->setBrush(Qt::NoBrush);
    p->drawRect(face);
    p->restore();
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
        paintSoftStrap(ctx);
        break;
    case SymbolKindHardStrap:
        paintHardStrap(ctx);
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
        // 投入退出按压板的样子画（用户 2026-11-17「投入退出为压板样式」），同软压板。
        paintSoftStrap(ctx);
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
