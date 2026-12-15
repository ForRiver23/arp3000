#include "symbol_shapes.h"

#include "arp/ui/curve_colors.h"
#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPointF>
#include <QPolygonF>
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

/* 信号灯、光字牌的灯面（用户 2026-11-17）：动作（合）红、正常（分或未接数据）绿、检修黄；
 * 不定品红（黄色已是检修色）。通讯中断不在这里：灯面留位置色，白底块由 SymbolRenderer::paint
 * 铺（用户 2026-11-27）。 */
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
    case SymbolState::Open:
    case SymbolState::Normal:
        break;
    }
    return ui::SymbolColors::open();
}

/* 光字牌（用户 2026-11-17 给的 NS3000 截图；2026-11-27「白边收敛做类3d效果」）：窄的浅灰凸边框，
 * 上、左两面亮，下、右两面暗，像凸起的牌子；牌面按位置色（faceColor）嵌在里面，上、左内沿
 * 一道阴影是凹进去的边，牌面上亮下暗一点，像灯光从里面透出来。通讯中断（interrupted）时边框
 * 整圈画白、不分亮暗，牌面留最后的位置色（用户 2026-11-27「通讯中断反白不应该保留原色彩吗」）。
 * 牌面上的字是关联遥信的描述，由名称标注写在牌面（SymbolRenderer::annunciatorFace）里。 */
void paintAnnunciatorPanel(ShapeContext &ctx, bool interrupted)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const QRectF face = SymbolRenderer::annunciatorFace(r);
    p->setPen(Qt::NoPen);
    if (interrupted) {
        p->setBrush(ui::SymbolColors::interruptedBlock());
        p->drawRect(r);
    } else {
        // 先整块铺暗面，再盖亮面的上、左两条，两块之间的斜接缝不漏底。
        p->setBrush(ui::SymbolColors::bezel(false));
        p->drawRect(r);
        QPolygonF lit;
        lit << r.bottomLeft() << r.topLeft() << r.topRight() << face.topRight() << face.topLeft()
            << face.bottomLeft();
        p->setBrush(ui::SymbolColors::panel(false));
        p->drawPolygon(lit);
    }
    if (!ctx.onDark() && !interrupted) {
        // 浅色底（图元库）上亮面和底色分不开，外面描一圈。
        p->setPen(roundPen(ui::SymbolColors::bezel(false), 1.0));
        p->setBrush(Qt::NoBrush);
        p->drawRect(r.adjusted(0.5, 0.5, -0.5, -0.5));
        p->setPen(Qt::NoPen);
    }
    const QColor color = faceColor(ctx.state());
    QLinearGradient glow(face.topLeft(), face.bottomLeft());
    glow.setColorAt(0.0, color.lighter(130));
    glow.setColorAt(0.45, color);
    glow.setColorAt(1.0, color.darker(112));
    p->setBrush(glow);
    p->drawRect(face);
    const qreal inset = qMax<qreal>(1.0, (face.left() - r.left()) * 0.5);
    QPolygonF shadow;
    shadow << face.bottomLeft() << face.topLeft() << face.topRight()
           << QPointF(face.right() - inset, face.top() + inset)
           << QPointF(face.left() + inset, face.top() + inset)
           << QPointF(face.left() + inset, face.bottom() - inset);
    p->setBrush(ui::SymbolColors::mark(ui::MarkTone::BevelShadow));
    p->drawPolygon(shadow);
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
    const QColor pos = ctx.position();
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
    p->setBrush(pos);
    p->drawRoundedRect(body, width / 2.0, width / 2.0);
    p->setPen(roundPen(ui::SymbolColors::ledFace(), qMax<qreal>(1.0, width * 0.16)));
    const qreal band = width * 0.32;
    p->drawLine(QPointF(-band, -(length - width)), QPointF(band, -(length - width)));
    p->drawLine(QPointF(-band, 0.0), QPointF(band, 0.0));
    p->restore();
}

/* 软压板：横置双端接线柱加中间连片。合（投入）时连片横直接通两柱、实心红；
 * 分（退出）时连片绕左柱向上摆开约 32°、实心绿，右接线柱露空心环；不定品红虚线。 */
void paintSoftStrap(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const QColor color = ctx.position();
    const qreal radius = qMin(r.height() * 0.26, r.width() * 0.13);
    const QPointF left(r.left() + r.width() * 0.10 + radius, r.center().y() + r.height() * 0.08);
    const QPointF right(r.right() - r.width() * 0.10 - radius, left.y());
    const qreal barH = qMax<qreal>(3.0, radius * 0.92);
    const qreal outline = qMax<qreal>(1.6, radius * 0.30);

    if (ctx.state() == SymbolState::Open) {
        // 退出：右接线柱空心环，连片从左柱向上斜开 30°，状态清晰无缺失感。
        p->setPen(roundPen(color, outline));
        p->setBrush(Qt::NoBrush);
        p->drawEllipse(right, radius, radius);

        const qreal span = (right.x() - left.x()) * 0.84;
        p->save();
        p->translate(left);
        p->rotate(-30.0);
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawRoundedRect(QRectF(0.0, -barH / 2.0, span, barH), barH / 2.0, barH / 2.0);
        p->restore();

        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawEllipse(left, radius, radius);
    } else if (ctx.state() == SymbolState::Indeterminate) {
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawEllipse(left, radius, radius);
        p->drawEllipse(right, radius, radius);
        QPen dashed(color, barH * 0.85, Qt::DashLine, Qt::FlatCap);
        p->setPen(dashed);
        p->drawLine(left, right);
    } else {
        // 投入（合）：水平粗连片贯通左右两接线柱。
        p->setPen(Qt::NoPen);
        p->setBrush(color);
        p->drawRoundedRect(QRectF(left.x(), left.y() - barH / 2.0, right.x() - left.x(), barH),
                           barH / 2.0, barH / 2.0);
        p->drawEllipse(left, radius, radius);
        p->drawEllipse(right, radius, radius);
    }
}

/* 投入退出（GRAID 5004）：独立的拨动开关指示牌（默认 76×32）。
 * 合/投入：鲜红底 + 右侧白滑块 + 左「投入」粗白字；分/退出：鲜绿底 + 左侧白滑块 + 右「退出」粗黑字；
 * 不定：品红底 + 居中滑块 + 「不定」；未接数据（Normal）：编辑态示意底。 */
void paintInOut(ShapeContext &ctx)
{
    QPainter *p = ctx.painter();
    const QRectF r = ctx.rect();
    const qreal w = ctx.weight();
    const bool isOpen = ctx.state() == SymbolState::Open;
    const bool isIndet = ctx.state() == SymbolState::Indeterminate;
    const bool isCommBreak = ctx.state() == SymbolState::CommBreak;
    const bool isMaint = ctx.state() == SymbolState::Maintenance;
    const bool isNormal = ctx.state() == SymbolState::Normal;

    QColor bg = ui::SymbolColors::mark(ui::MarkTone::AlarmFill);
    QColor edge = ui::SymbolColors::mark(ui::MarkTone::AlarmEdge);
    QColor fg = ui::SymbolColors::mark(ui::MarkTone::LightText);
    QString text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "投入");
    if (isOpen) {
        bg = ui::SymbolColors::mark(ui::MarkTone::StrapRunFill);
        edge = ui::SymbolColors::mark(ui::MarkTone::RunBright);
        fg = ui::SymbolColors::mark(ui::MarkTone::RunText);
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "退出");
    } else if (isIndet) {
        bg = ui::SymbolColors::indeterminate();
        edge = ui::SymbolColors::mark(ui::MarkTone::IndeterminateEdge);
        fg = ui::SymbolColors::mark(ui::MarkTone::LightText);
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "不定");
    } else if (isCommBreak) {
        bg = ui::SymbolColors::mark(ui::MarkTone::StrapCommBreak);
        edge = ui::SymbolColors::mark(ui::MarkTone::LightText);
        fg = ui::SymbolColors::mark(ui::MarkTone::PaperText);
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "中断");
    } else if (isMaint) {
        bg = ui::SymbolColors::maintenanceTag();
        edge = ui::SymbolColors::mark(ui::MarkTone::StrapMaintenanceEdge);
        fg = ui::SymbolColors::mark(ui::MarkTone::MaintenanceText);
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "检修");
    } else if (isNormal) {
        bg = ctx.onDark() ? ui::SymbolColors::mark(ui::MarkTone::StrapIdleDark) : ui::SymbolColors::mark(ui::MarkTone::StrapIdlePaper);
        edge = ui::SymbolColors::bezel(ctx.onDark());
        fg = ui::SymbolColors::ink(ctx.onDark());
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "投退");
    }

    const qreal border = qBound<qreal>(1.4, qMin(r.width(), r.height()) * 0.06, 2.4);
    const QRectF pill = r.adjusted(border * 0.5, border * 0.5, -border * 0.5, -border * 0.5);
    const qreal rad = pill.height() * 0.5;
    p->setPen(roundPen(edge, border));
    p->setBrush(bg);
    p->drawRoundedRect(pill, rad, rad);

    const qreal pad = qMax<qreal>(2.0, pill.height() * 0.13);
    const qreal knobD = qMax<qreal>(6.0, pill.height() - pad * 2.0);
    const bool centerText = isIndet || isCommBreak || isMaint;
    QRectF knobRect;
    QRectF textRect;
    if (isOpen) {
        knobRect = QRectF(pill.left() + pad, pill.top() + pad, knobD, knobD);
        textRect = QRectF(knobRect.right() + 2.0, pill.top(),
                          qMax<qreal>(0.0, pill.right() - knobRect.right() - pad - 2.0), pill.height());
    } else if (centerText) {
        knobRect = QRectF(pill.center().x() - knobD * 0.5, pill.top() + pad, knobD, knobD);
        textRect = pill;
    } else {
        knobRect = QRectF(pill.right() - pad - knobD, pill.top() + pad, knobD, knobD);
        textRect = QRectF(pill.left() + pad, pill.top(),
                          qMax<qreal>(0.0, knobRect.left() - pill.left() - pad - 2.0), pill.height());
    }

    if (!centerText) {
        p->setPen(QPen(ui::SymbolColors::mark(ui::MarkTone::KnobShadow), qMax<qreal>(0.8, w * 0.5)));
        p->setBrush(ui::SymbolColors::mark(ui::MarkTone::KnobFace));
        p->drawEllipse(knobRect);
    }

    if (textRect.width() >= 12.0 && textRect.height() >= 8.0) {
        p->save();
        QFont font = p->font();
        font.setBold(true);
        int px = qBound(8, qRound(textRect.height() * 0.50), 16);
        while (px > 7) {
            font.setPixelSize(px);
            if (QFontMetrics(font).horizontalAdvance(text) <= textRect.width() - 2.0) {
                break;
            }
            --px;
        }
        font.setPixelSize(px);
        p->setFont(font);
        p->setPen(fg);
        p->drawText(textRect, Qt::AlignCenter, text);
        p->restore();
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
    const QColor pos = ctx.position();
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
    p->setBrush(pos);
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

/* 时间：黑底数码管，只画亮段（绿），显示 yy-MM-dd HH:mm:ss。look.text 空时画当前时间。 */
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
    drawSevenSegment(p, r.adjusted(pad, pad, -pad, -pad), text, ui::SymbolColors::ledOn());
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

void paintSecondaryShape(ShapeContext &ctx, SymbolKind kind, const SymbolLook &look)
{
    ctx.painter()->save();
    switch (kind) {
    case SymbolKindAnnunciatorPanel:
        paintAnnunciatorPanel(ctx, look.interrupted);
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
        paintInOut(ctx);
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
