#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QtMath>

#include <cmath>

namespace arp {
namespace symbols {
namespace detail {

namespace {

const qreal kPi = 3.14159265358979323846;
// 表盘、棒图没给量程时按 0～100 画。
const double kDefaultScale = 100.0;

// 潮流方向：绝对值小于量程的这一比例（没给量程时小于 kFlowIdleAbs）算待机，不画方向。
const double kFlowIdleRatio = 0.005;
const double kFlowIdleAbs = 1e-3;
// 表盘的刻度弧：从左下 225° 顺时针扫到右下 -45°，共 270°（工业指针表的惯例）。
const qreal kDialStart = 225.0;
const qreal kDialSpan = 270.0;

QColor dimInk(const SymbolLook &look)
{
    QColor color = ui::SymbolColors::ink(look.onDark);
    color.setAlphaF(0.35);
    return color;
}

/* 主值的字：刷新器给了就用（已按显示格式和单位排好，数据不可信时是 ***）；有值没字按 decimals
 * 位小数（同组态缺省的显示格式）；没值写 --。 */
QString valueText(const SymbolLook &look, int decimals = 2)
{
    if (!look.text.isEmpty()) {
        return look.text;
    }
    return look.gaugeHasValue ? QString::number(look.gaugeValue, 'f', decimals)
                              : QStringLiteral("--");
}

/* 表盘、棒图的量程：下限 gaugeMin（0 或负的满量程），上限 gaugeMax（没给按 0～100）。 */
void scaleOf(const SymbolLook &look, double *low, double *high)
{
    *high = look.gaugeMax > 0.0 ? look.gaugeMax : kDefaultScale;
    *low = look.gaugeMin < 0.0 ? qMax(look.gaugeMin, -*high * 10.0) : 0.0;
}

/* 值超出量程：1 超上限、-1 超下限、0 在量程里（没值也是 0）。 */
int overRange(const SymbolLook &look, double low, double high)
{
    if (!look.gaugeHasValue) {
        return 0;
    }
    return look.gaugeValue > high ? 1 : (look.gaugeValue < low ? -1 : 0);
}

/* 潮流方向的待机门槛：绝对值小于它不画方向、不动。 */
double flowIdle(const SymbolLook &look)
{
    return look.gaugeMax > 0.0 ? look.gaugeMax * kFlowIdleRatio : kFlowIdleAbs;
}

/* 读数和值的高亮色：越限或超量程时告警红。 */
bool alarming(const SymbolLook &look, int range)
{
    return look.overLimit || range != 0;
}

/* 超量程的端点三角：尖在 tip，朝 dir（单位向量）指出去，告警红实心。 */
void rangeArrow(QPainter *painter, const QPointF &tip, const QPointF &dir, qreal size)
{
    const QPointF normal(-dir.y(), dir.x());
    const QPointF base = tip - dir * size;
    QPolygonF head;
    head << tip << base + normal * size * 0.6 << base - normal * size * 0.6;
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::closed());
    painter->drawPolygon(head);
}

void drawText(QPainter *painter, const QRectF &box, const QString &text, int pixel, bool bold,
              const QColor &color, int flags = Qt::AlignCenter)
{
    if (text.isEmpty() || box.width() <= 0.0) {
        return;
    }
    // 放不下先缩字号（最多缩到六成、不小于 7 像素），再放不下才省略（同 symbol_shapes_gauge.cpp）。
    QFont font = painter->font();
    int size = qMax(5, pixel);
    const int smallest = qMin(size, qMax(7, qRound(size * 0.6)));
    font.setBold(bold || font.bold());
    font.setPixelSize(size);
    while (size > smallest && QFontMetricsF(font).horizontalAdvance(text) > box.width()) {
        font.setPixelSize(--size);
    }
    painter->save();
    painter->setFont(font);
    painter->setPen(color);
    const QFontMetricsF metrics(font);
    painter->drawText(box, flags, metrics.elidedText(text, Qt::ElideRight, box.width()));
    painter->restore();
}

/* 潮流方向箭杆 shaft 里的一串深色人字（尖朝 reverse 定的方向），按相位 phase（0～1，一圈走一格）
 * 往箭头那头走，出了箭杆就裁掉，箭头本身留实心。人字的间隔按箭杆粗细定，图元拉长时人字变多、
 * 不拉开。 */
void drawFlowChevrons(QPainter *painter, const QRectF &shaft, bool reverse, qreal phase,
                      const SymbolLook &look)
{
    const qreal half = shaft.height() * 0.3;
    const qreal depth = half * 0.9;
    const int count = qMax(2, qRound(shaft.width() / (shaft.height() * 2.0)));
    const qreal step = shaft.width() / count;
    const qreal mid = shaft.center().y();
    QPainterPath path;
    for (int i = -1; i <= count; ++i) {
        const qreal along = step * (i + phase);
        const qreal x = reverse ? shaft.right() - along : shaft.left() + along;
        const qreal back = reverse ? x + depth : x - depth;
        path.moveTo(back, mid - half);
        path.lineTo(x, mid);
        path.lineTo(back, mid + half);
    }
    painter->save();
    painter->setClipRect(shaft, Qt::IntersectClip);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(ui::SymbolColors::panel(look.onDark),
                         qMax<qreal>(1.0, shaft.height() * 0.16), Qt::SolidLine, Qt::FlatCap,
                         Qt::MiterJoin));
    painter->drawPath(path);
    painter->restore();
}

/* 潮流方向：一支粗箭头。正值（受进、送出按现场约定，发电为正）箭头朝右，负值自动朝左，都用强调色，
 * 箭杆里一串深色人字往箭头那头走（运行画面按功率走，animAngle）；绝对值很小时画一支两头的空心
 * 箭头写「待机」；没数据、数据不可信只画暗色空心箭头，这两种都不画人字。值写在箭头下面。横放在
 * 线路上用；竖着的母线、线路在画面上把图元转 90°。 */
void paintPowerFlow(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const bool known = look.gaugeHasValue;
    const bool standby = known && std::fabs(look.gaugeValue) < flowIdle(look);
    const bool reverse = known && !standby && look.gaugeValue < 0.0;
    const qreal mid = rect.top() + h * 0.32;
    const qreal shaft = h * 0.13;
    const qreal headLen = qMin(w * 0.2, h * 0.5);
    const qreal headHalf = h * 0.27;
    const qreal left = rect.left() + w * 0.06;
    const qreal right = rect.right() - w * 0.06;
    QPainterPath arrow;
    if (standby || !known) {
        // 两头的箭头：待机、没数据时不表示方向。
        arrow.moveTo(left, mid);
        arrow.lineTo(left + headLen, mid - headHalf);
        arrow.lineTo(left + headLen, mid - shaft);
        arrow.lineTo(right - headLen, mid - shaft);
        arrow.lineTo(right - headLen, mid - headHalf);
        arrow.lineTo(right, mid);
        arrow.lineTo(right - headLen, mid + headHalf);
        arrow.lineTo(right - headLen, mid + shaft);
        arrow.lineTo(left + headLen, mid + shaft);
        arrow.lineTo(left + headLen, mid + headHalf);
        arrow.closeSubpath();
    } else {
        const qreal tip = reverse ? left : right;
        const qreal tail = reverse ? right : left;
        const qreal neck = reverse ? left + headLen : right - headLen;
        arrow.moveTo(tail, mid - shaft);
        arrow.lineTo(neck, mid - shaft);
        arrow.lineTo(neck, mid - headHalf);
        arrow.lineTo(tip, mid);
        arrow.lineTo(neck, mid + headHalf);
        arrow.lineTo(neck, mid + shaft);
        arrow.lineTo(tail, mid + shaft);
        arrow.closeSubpath();
    }
    const qreal pen = qMax<qreal>(1.0, h * 0.03);
    if (known && !standby) {
        const QColor active = look.overLimit ? ui::SymbolColors::closed()
                                             : ui::SymbolColors::gaugeAccent();
        painter->setPen(QPen(active, pen, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        painter->setBrush(active);
    } else {
        painter->setPen(QPen(known ? ink : dimInk(look), pen, Qt::SolidLine, Qt::SquareCap,
                             Qt::MiterJoin));
        painter->setBrush(Qt::NoBrush);
    }
    painter->drawPath(arrow);
    if (known && !standby) {
        const QRectF body(reverse ? left + headLen : left, mid - shaft, right - left - headLen,
                          shaft * 2.0);
        drawFlowChevrons(painter, body, reverse, look.animAngle / 360.0, look);
    }
    QString text = valueText(look);
    if (standby && look.text.isEmpty()) {
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "待机");
    } else if (standby) {
        text = QCoreApplication::translate("arp::symbols::SymbolRenderer", "%1 待机")
                   .arg(look.text);
    }
    // 读数（含没数据的 --、不可信的 ***）一律墨色粗体，同表盘、棒图、档位的亮度；只有箭头压暗。
    drawText(painter, QRectF(rect.left(), rect.top() + h * 0.66, w, h * 0.34), text,
             qRound(h * 0.26), true, look.overLimit && known ? ui::SymbolColors::closed() : ink);
}

/* 圆形表盘：270° 刻度弧（暗色底弧，从零点到当前值的一段亮绿，越限、超量程换告警红），10 格大
 * 刻度、两端写量程下限和上限，指针指到当前值，中心轴帽；读数写在下面 90° 的缺口里。量程下限为负
 * 时（正负两向）零点在弧顶，值弧从零点往左、右走，零点处多一道长刻度。值超出量程时指针停在端点，
 * 端点外画告警红三角。没数据时指针停在零点、读数写 -- 或 ***。 */
void paintDialGauge(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    // 版面（按短边 side 的比例）：圆心在上 0.44 处、刻度弧半径 0.40；弧两端在圆心下 r·sin45°
    // （约 0.72），量程上下限写在两端正下方（0.74～0.84），读数写在它们下面一行（0.84～1.0），
    // 三者上下错开、不论读数多宽都不压到刻度数字（2026-11-30 实机：220 的表盘上「35.32 kV」左右
    // 压到了 0 和 40）。
    const qreal side = qMin(rect.width(), rect.height());
    const QRectF face(rect.center().x() - side / 2.0, rect.center().y() - side / 2.0, side, side);
    const QPointF c(face.center().x(), face.top() + side * 0.44);
    const qreal r = side * 0.40;
    const qreal pen = qMax<qreal>(1.5, side * 0.05);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    double low = 0.0;
    double high = 0.0;
    scaleOf(look, &low, &high);
    const int range = overRange(look, low, high);
    const bool alarm = alarming(look, range);
    const double span = high - low;
    const qreal zeroRatio = qBound(0.0, (0.0 - low) / span, 1.0);
    const qreal ratio =
        look.gaugeHasValue ? qBound(0.0, (look.gaugeValue - low) / span, 1.0) : zeroRatio;
    const QRectF arcBox(c.x() - r, c.y() - r, r * 2.0, r * 2.0);
    // Qt 的弧角以 1/16 度计，逆时针为正；刻度从 225° 顺时针走。
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(dimInk(look), pen, Qt::SolidLine, Qt::FlatCap));
    painter->drawArc(arcBox, qRound(kDialStart * 16), qRound(-kDialSpan * 16));
    if (look.gaugeHasValue && !qFuzzyCompare(1.0 + ratio, 1.0 + zeroRatio)) {
        painter->setPen(QPen(alarm ? ui::SymbolColors::closed() : ui::SymbolColors::open(), pen,
                             Qt::SolidLine, Qt::FlatCap));
        painter->drawArc(arcBox, qRound((kDialStart - kDialSpan * zeroRatio) * 16),
                         qRound(-kDialSpan * (ratio - zeroRatio) * 16));
    }
    painter->setPen(QPen(ink, qMax<qreal>(1.0, side * 0.012)));
    for (int i = 0; i <= 10; ++i) {
        const qreal a = (kDialStart - kDialSpan * i / 10.0) * kPi / 180.0;
        const qreal inner = i % 5 == 0 ? r * 0.72 : r * 0.8;
        painter->drawLine(QPointF(c.x() + qCos(a) * inner, c.y() - qSin(a) * inner),
                          QPointF(c.x() + qCos(a) * r * 0.88, c.y() - qSin(a) * r * 0.88));
    }
    const qreal endX = r * 0.7071;
    const qreal labelTop = c.y() + endX + side * 0.02;
    const qreal labelHeight = side * 0.1;
    const int labelPixel = qRound(side * 0.085);
    drawText(painter, QRectF(c.x() - endX - side * 0.15, labelTop, side * 0.3, labelHeight),
             QString::number(low, 'g', 4), labelPixel, false, ink);
    drawText(painter, QRectF(c.x() + endX - side * 0.15, labelTop, side * 0.3, labelHeight),
             QString::number(high, 'g', 4), labelPixel, false, ink);
    // 超量程：端点外一个告警红三角，顺着刻度弧往外指。
    if (range != 0) {
        const qreal end = range > 0 ? kDialStart - kDialSpan : kDialStart;
        const qreal a = end * kPi / 180.0;
        const QPointF at(c.x() + qCos(a) * r, c.y() - qSin(a) * r);
        // 弧的切线方向：超上限顺时针、超下限逆时针。
        const QPointF tangent = range > 0 ? QPointF(qSin(a), qCos(a)) : QPointF(-qSin(a), -qCos(a));
        rangeArrow(painter, at + tangent * side * 0.1, tangent, side * 0.1);
    }
    // 指针：细长的三角，根部过轴心一点。
    const qreal a = (kDialStart - kDialSpan * ratio) * kPi / 180.0;
    const QPointF dir(qCos(a), -qSin(a));
    const QPointF normal(-dir.y(), dir.x());
    const qreal needleW = side * 0.025;
    QPolygonF needle;
    needle << QPointF(c.x() + dir.x() * r * 0.82, c.y() + dir.y() * r * 0.82)
           << QPointF(c.x() + normal.x() * needleW - dir.x() * r * 0.12,
                      c.y() + normal.y() * needleW - dir.y() * r * 0.12)
           << QPointF(c.x() - normal.x() * needleW - dir.x() * r * 0.12,
                      c.y() - normal.y() * needleW - dir.y() * r * 0.12);
    painter->setPen(Qt::NoPen);
    painter->setBrush(look.gaugeHasValue ? (alarm ? ui::SymbolColors::closed() : ink)
                                         : dimInk(look));
    painter->drawPolygon(needle);
    painter->setBrush(ink);
    painter->drawEllipse(c, side * 0.05, side * 0.05);
    const qreal valueTop = labelTop + labelHeight;
    drawText(painter, QRectF(face.left(), valueTop, side, face.bottom() - valueTop),
             valueText(look, 1), qRound(side * 0.13), true,
             alarm && look.gaugeHasValue ? ui::SymbolColors::closed() : ink);
}

/* 模拟量棒图：竖向刻度柱，从零点按量程填运行绿，越限、超量程换告警红；右侧 10 格刻度，顶端写
 * 量程上限、底端写下限，正负两向时零点处多写一个 0、多一道长刻度，柱从零点往上或往下走。值超出量程
 * 时柱填满到端点，端点外画告警红三角。读数写在柱下。没数据时柱空着。 */
void paintBarGauge(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    double low = 0.0;
    double high = 0.0;
    scaleOf(look, &low, &high);
    const int range = overRange(look, low, high);
    const bool alarm = alarming(look, range);
    const double span = high - low;
    const qreal zeroRatio = qBound(0.0, (0.0 - low) / span, 1.0);
    const qreal ratio =
        look.gaugeHasValue ? qBound(0.0, (look.gaugeValue - low) / span, 1.0) : zeroRatio;
    const qreal pen = qMax<qreal>(1.0, w * 0.025);
    const QRectF track(rect.left() + w * 0.18, rect.top() + h * 0.08, w * 0.3, h * 0.7);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(ui::SymbolColors::panel(look.onDark));
    painter->drawRect(track);
    const QRectF inner = track.adjusted(pen * 1.5, pen * 1.5, -pen * 1.5, -pen * 1.5);
    if (look.gaugeHasValue && !qFuzzyCompare(1.0 + ratio, 1.0 + zeroRatio)) {
        const qreal zeroY = inner.bottom() - inner.height() * zeroRatio;
        const qreal valueY = inner.bottom() - inner.height() * ratio;
        painter->setPen(Qt::NoPen);
        painter->setBrush(alarm ? ui::SymbolColors::closed() : ui::SymbolColors::open());
        painter->drawRect(QRectF(QPointF(inner.left(), qMin(zeroY, valueY)),
                                 QPointF(inner.right(), qMax(zeroY, valueY))));
    }
    painter->setPen(QPen(ink, qMax<qreal>(1.0, w * 0.015)));
    for (int i = 0; i <= 10; ++i) {
        const qreal y = track.bottom() - track.height() * i / 10.0;
        const qreal len = i % 5 == 0 ? w * 0.14 : w * 0.08;
        painter->drawLine(QPointF(track.right() + w * 0.04, y),
                          QPointF(track.right() + w * 0.04 + len, y));
    }
    const int labelPixel = qRound(qMin(w * 0.16, h * 0.07));
    const qreal labelX = track.right() + w * 0.2;
    drawText(painter, QRectF(labelX, track.top() - h * 0.04, rect.right() - labelX, h * 0.08),
             QString::number(high, 'g', 4), labelPixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    drawText(painter, QRectF(labelX, track.bottom() - h * 0.04, rect.right() - labelX, h * 0.08),
             QString::number(low, 'g', 4), labelPixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    if (low < 0.0) {
        // 正负两向：零点一道横贯柱子的线，旁边写 0。
        const qreal zeroY = track.bottom() - track.height() * zeroRatio;
        painter->setPen(QPen(ink, qMax<qreal>(1.0, w * 0.02)));
        painter->drawLine(QPointF(track.left() - w * 0.04, zeroY),
                          QPointF(track.right() + w * 0.18, zeroY));
        drawText(painter, QRectF(labelX, zeroY - h * 0.04, rect.right() - labelX, h * 0.08),
                 QStringLiteral("0"), labelPixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    }
    if (range != 0) {
        const qreal cx = track.center().x();
        const qreal size = qMin(w * 0.16, h * 0.05);
        rangeArrow(painter,
                   range > 0 ? QPointF(cx, track.top() - size * 1.2)
                             : QPointF(cx, track.bottom() + size * 1.2),
                   range > 0 ? QPointF(0.0, -1.0) : QPointF(0.0, 1.0), size);
    }
    drawText(painter, QRectF(rect.left(), rect.top() + h * 0.84, w, h * 0.15), valueText(look, 1),
             qRound(qMin(w * 0.2, h * 0.1)), true,
             alarm && look.gaugeHasValue ? ui::SymbolColors::closed() : ink);
}

/* 档位窗里的读数：纯数字和 -- 用七段数码管（同遥测显示，字形不靠字库）；*** 这类别的字用粗体，
 * 字号按窗宽收，放得下为止。 */
void drawTapReading(QPainter *painter, const QRectF &digits, const QString &text, const QColor &on)
{
    bool segments = !text.isEmpty();
    for (int i = 0; i < text.size() && segments; ++i) {
        segments = text.at(i).isDigit() || text.at(i) == QLatin1Char('-');
    }
    if (segments) {
        drawSevenSegment(painter, digits, text, on);
        return;
    }
    QFont font = painter->font();
    font.setBold(true);
    int pixel = qMax(7, qRound(digits.height() * 0.8));
    font.setPixelSize(pixel);
    while (pixel > 7 && QFontMetricsF(font).horizontalAdvance(text) > digits.width()) {
        font.setPixelSize(--pixel);
    }
    painter->save();
    painter->setFont(font);
    painter->setPen(on);
    painter->drawText(digits, Qt::AlignCenter, text);
    painter->restore();
}

/* 主变档位：圆角面板（同遥测显示的面板与数码管窗），左边数码管窗里用七段数码管写整数档位，左上
 * 一行「档位 1-最高档」（不小于 12 像素，缺省 112×84 时约 14 像素，同画面上的量测字）；右边上、下
 * 两个三角：辅助遥测为正（正在升档）上三角亮、为负（正在降档）下三角亮，其余暗；亮的用强调色，不与
 * 合红分绿混用。越限（overLimit），或给了最高档而档位不在 1～最高档里（多是 BCD 采集坏了）时，
 * 数码管字换告警红、窗框描红。没数据时窗里写暗色的 --，数据不可信写白色 ***。 */
void paintTapChanger(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const qreal pen = qMax<qreal>(1.0, h * 0.025);
    const QRectF panel = rect.adjusted(pen, pen, -pen, -pen);
    const long tap = look.gaugeHasValue ? qRound64(look.gaugeValue) : 0;
    const bool abnormal = look.gaugeHasValue &&
                          (look.overLimit ||
                           (look.gaugeMax > 0.0 && (tap < 1 || tap > qRound64(look.gaugeMax))));
    painter->setPen(QPen(ui::SymbolColors::bezel(look.onDark), pen));
    painter->setBrush(ui::SymbolColors::panel(look.onDark));
    painter->drawRoundedRect(panel, h * 0.12, h * 0.12);
    const int titlePixel = qMax(12, qRound(h * 0.17));
    const qreal titleHeight = qMax<qreal>(h * 0.24, titlePixel * 1.3);
    // 标题行上下各留一点，字不贴面板的边框，也不贴数码管窗。
    const qreal titleTop = panel.top() + h * 0.04;
    drawText(painter, QRectF(panel.left() + w * 0.06, titleTop, w * 0.88, titleHeight),
             look.gaugeMax > 0.0
                 ? QCoreApplication::translate("arp::symbols::SymbolRenderer", "档位 1-%1")
                       .arg(qRound(look.gaugeMax))
                 : QCoreApplication::translate("arp::symbols::SymbolRenderer", "档位"),
             titlePixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    const qreal windowTop = titleTop + titleHeight + h * 0.02;
    const QRectF window(panel.left() + w * 0.06, windowTop, w * 0.58,
                        qMax<qreal>(4.0, panel.bottom() - h * 0.08 - windowTop));
    painter->setPen(QPen(abnormal ? ui::SymbolColors::closed() : ui::SymbolColors::bezel(look.onDark),
                         abnormal ? pen * 2.0 : pen));
    painter->setBrush(ui::SymbolColors::ledFace());
    painter->drawRoundedRect(window, h * 0.05, h * 0.05);
    QString text = look.text;
    if (text.isEmpty()) {
        text = look.gaugeHasValue ? QString::number(tap) : QStringLiteral("--");
    }
    const bool trusted = text != QLatin1String("***");
    QColor on = ui::SymbolColors::ledOn();
    if (!look.gaugeHasValue && trusted) {
        on = ui::SymbolColors::mark(ui::MarkTone::LedNoDataOn);
    } else if (!trusted) {
        on = ui::SymbolColors::mark(ui::MarkTone::LightText);
    } else if (abnormal) {
        on = ui::SymbolColors::closed();
    }
    const qreal padY = window.height() * 0.16;
    drawTapReading(painter, window.adjusted(window.width() * 0.1, padY, -window.width() * 0.1, -padY),
                   text, on);
    const bool rising = look.gaugeHasAux && look.gaugeAux > 0.0;
    const bool lowering = look.gaugeHasAux && look.gaugeAux < 0.0;
    // 两个三角在窗的右边，上下各占窗高的一半，中间隔开一点。
    const qreal ax = (window.right() + panel.right()) / 2.0;
    const qreal half = qMin(w * 0.09, (panel.right() - window.right()) * 0.36);
    const qreal mid = window.center().y();
    const qreal gap = window.height() * 0.08;
    QPolygonF up;
    up << QPointF(ax, window.top()) << QPointF(ax + half, mid - gap)
       << QPointF(ax - half, mid - gap);
    QPolygonF down;
    down << QPointF(ax, window.bottom()) << QPointF(ax + half, mid + gap)
         << QPointF(ax - half, mid + gap);
    painter->setPen(Qt::NoPen);
    painter->setBrush(rising ? ui::SymbolColors::gaugeAccent() : dimInk(look));
    painter->drawPolygon(up);
    painter->setBrush(lowering ? ui::SymbolColors::gaugeAccent() : dimInk(look));
    painter->drawPolygon(down);
}

}  // namespace

qreal monitorAnimationRate(SymbolKind kind, const SymbolLook &look)
{
    // 只有潮流方向会动：人字每秒走 0.3～1.5 格，按功率的绝对值占额定功率；没填额定功率 0.8 格
    // （同储能）。待机、没数据、数据不可信不动。
    if (kind != SymbolKindPowerFlow || !look.gaugeHasValue) {
        return 0.0;
    }
    const double power = std::fabs(look.gaugeValue);
    if (power < flowIdle(look)) {
        return 0.0;
    }
    return look.gaugeMax > 0.0 ? 0.3 + 1.2 * qMin(power / look.gaugeMax, 1.0) : 0.8;
}

void paintMonitorGauge(QPainter *painter, SymbolKind kind, const QRectF &rect,
                       const SymbolLook &look)
{
    switch (kind) {
    case SymbolKindPowerFlow:
        paintPowerFlow(painter, rect, look);
        break;
    case SymbolKindDialGauge:
        paintDialGauge(painter, rect, look);
        break;
    case SymbolKindBarGauge:
        paintBarGauge(painter, rect, look);
        break;
    case SymbolKindTapChanger:
        paintTapChanger(painter, rect, look);
        break;
    default:
        break;
    }
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
