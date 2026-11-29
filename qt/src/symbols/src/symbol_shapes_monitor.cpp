#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"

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

QString trMonitor(const char *text)
{
    return QCoreApplication::translate("arp::symbols::SymbolRenderer", text);
}

QColor dimInk(const SymbolLook &look)
{
    QColor color = ui::SymbolColors::ink(look.onDark);
    color.setAlphaF(0.35);
    return color;
}

/* 主值的字：刷新器给了就用（已按显示格式和单位排好，数据不可信时是 ***）；有值没字按两位小数；
 * 没值写 --。 */
QString valueText(const SymbolLook &look)
{
    if (!look.text.isEmpty()) {
        return look.text;
    }
    return look.gaugeHasValue ? QString::number(look.gaugeValue, 'f', 2) : QStringLiteral("--");
}

void drawText(QPainter *painter, const QRectF &box, const QString &text, int pixel, bool bold,
              const QColor &color, int flags = Qt::AlignCenter)
{
    if (text.isEmpty() || box.width() <= 0.0) {
        return;
    }
    QFont font = painter->font();
    font.setPixelSize(qMax(5, pixel));
    font.setBold(bold || font.bold());
    painter->save();
    painter->setFont(font);
    painter->setPen(color);
    const QFontMetricsF metrics(font);
    painter->drawText(box, flags, metrics.elidedText(text, Qt::ElideRight, box.width()));
    painter->restore();
}

/* 值的高亮色：越限告警红，其余运行绿。 */
QColor valueColor(const SymbolLook &look)
{
    return look.overLimit ? ui::SymbolColors::closed() : ui::SymbolColors::open();
}

/* 潮流方向：一支粗箭头。正值（受进、送出按现场约定，发电为正）箭头朝右，负值自动朝左，都用强调色；
 * 绝对值很小时画一支两头的空心箭头写「待机」；没数据、数据不可信只画暗色空心箭头。值写在箭头
 * 下面。横放在线路上用；竖着的母线、线路在画面上把图元转 90°。 */
void paintPowerFlow(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const double idle = look.gaugeMax > 0.0 ? look.gaugeMax * kFlowIdleRatio : kFlowIdleAbs;
    const bool known = look.gaugeHasValue;
    const bool standby = known && std::fabs(look.gaugeValue) < idle;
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
    QString text = valueText(look);
    if (standby && look.text.isEmpty()) {
        text = trMonitor("待机");
    } else if (standby) {
        text = trMonitor("%1 待机").arg(look.text);
    }
    drawText(painter, QRectF(rect.left(), rect.top() + h * 0.66, w, h * 0.34), text,
             qRound(h * 0.26), true, known ? ink : dimInk(look));
}

/* 圆形表盘：270° 刻度弧（暗色底弧，从 0 到当前值的一段亮绿，越限换告警红），10 格大刻度、
 * 两端写 0 和量程，指针指到当前值，中心轴帽；读数写在下面 90° 的缺口里。没数据时指针停在 0、
 * 读数写 -- 或 ***。 */
void paintDialGauge(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal side = qMin(rect.width(), rect.height());
    const QPointF c(rect.center().x(), rect.top() + rect.height() * 0.5);
    const qreal r = side * 0.42;
    const qreal pen = qMax<qreal>(1.5, side * 0.05);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const double max = look.gaugeMax > 0.0 ? look.gaugeMax : kDefaultScale;
    const qreal ratio = look.gaugeHasValue ? qBound(0.0, look.gaugeValue / max, 1.0) : 0.0;
    const QRectF arcBox(c.x() - r, c.y() - r, r * 2.0, r * 2.0);
    // Qt 的弧角以 1/16 度计，逆时针为正；刻度从 225° 顺时针走。
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(dimInk(look), pen, Qt::SolidLine, Qt::FlatCap));
    painter->drawArc(arcBox, qRound(kDialStart * 16), qRound(-kDialSpan * 16));
    if (look.gaugeHasValue && ratio > 0.0) {
        painter->setPen(QPen(valueColor(look), pen, Qt::SolidLine, Qt::FlatCap));
        painter->drawArc(arcBox, qRound(kDialStart * 16), qRound(-kDialSpan * ratio * 16));
    }
    painter->setPen(QPen(ink, qMax<qreal>(1.0, side * 0.012)));
    for (int i = 0; i <= 10; ++i) {
        const qreal a = (kDialStart - kDialSpan * i / 10.0) * kPi / 180.0;
        const qreal inner = i % 5 == 0 ? r * 0.72 : r * 0.8;
        painter->drawLine(QPointF(c.x() + qCos(a) * inner, c.y() - qSin(a) * inner),
                          QPointF(c.x() + qCos(a) * r * 0.88, c.y() - qSin(a) * r * 0.88));
    }
    const int labelPixel = qRound(side * 0.09);
    const qreal labelY = c.y() + r * 0.62;
    drawText(painter, QRectF(c.x() - r * 0.95, labelY, r * 0.6, side * 0.12),
             QStringLiteral("0"), labelPixel, false, ink);
    drawText(painter, QRectF(c.x() + r * 0.35, labelY, r * 0.6, side * 0.12),
             QString::number(max, 'g', 4), labelPixel, false, ink);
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
    painter->setBrush(look.gaugeHasValue ? (look.overLimit ? ui::SymbolColors::closed() : ink)
                                         : dimInk(look));
    painter->drawPolygon(needle);
    painter->setBrush(ink);
    painter->drawEllipse(c, side * 0.05, side * 0.05);
    drawText(painter, QRectF(rect.left(), c.y() + r * 0.72, rect.width(), side * 0.2),
             valueText(look), qRound(side * 0.13), true,
             look.overLimit ? ui::SymbolColors::closed() : ink);
}

/* 模拟量棒图：竖向刻度柱，从下往上按量程填运行绿，越限换告警红；右侧 10 格刻度，顶端写量程、
 * 底端写 0；读数写在柱下。没数据时柱空着。 */
void paintBarGauge(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const double max = look.gaugeMax > 0.0 ? look.gaugeMax : kDefaultScale;
    const qreal ratio = look.gaugeHasValue ? qBound(0.0, look.gaugeValue / max, 1.0) : 0.0;
    const qreal pen = qMax<qreal>(1.0, w * 0.025);
    const QRectF track(rect.left() + w * 0.18, rect.top() + h * 0.08, w * 0.3, h * 0.7);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(ui::SymbolColors::panel(look.onDark));
    painter->drawRect(track);
    if (look.gaugeHasValue && ratio > 0.0) {
        const QRectF inner = track.adjusted(pen * 1.5, pen * 1.5, -pen * 1.5, -pen * 1.5);
        painter->setPen(Qt::NoPen);
        painter->setBrush(valueColor(look));
        painter->drawRect(QRectF(inner.left(), inner.bottom() - inner.height() * ratio,
                                 inner.width(), inner.height() * ratio));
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
             QString::number(max, 'g', 4), labelPixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    drawText(painter, QRectF(labelX, track.bottom() - h * 0.04, rect.right() - labelX, h * 0.08),
             QStringLiteral("0"), labelPixel, false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    drawText(painter, QRectF(rect.left(), rect.top() + h * 0.82, w, h * 0.16), valueText(look),
             qRound(qMin(w * 0.2, h * 0.1)), true,
             look.overLimit ? ui::SymbolColors::closed() : ink);
}

/* 主变档位：圆角面板（同遥测显示的面板与数码管窗），左边数码管窗里写整数档位，左上一行小字
 * 「档位 1-最高档」；右边上、下两个三角：辅助遥测为正（正在升档）上三角亮、为负（正在降档）下三角
 * 亮，其余暗。没数据时窗里写 -- 或 ***。 */
void paintTapChanger(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const qreal pen = qMax<qreal>(1.0, h * 0.025);
    const QRectF panel = rect.adjusted(pen, pen, -pen, -pen);
    painter->setPen(QPen(ui::SymbolColors::bezel(look.onDark), pen));
    painter->setBrush(ui::SymbolColors::panel(look.onDark));
    painter->drawRoundedRect(panel, h * 0.12, h * 0.12);
    drawText(painter, QRectF(panel.left() + w * 0.06, panel.top() + h * 0.04, w * 0.6, h * 0.2),
             look.gaugeMax > 0.0 ? trMonitor("档位 1-%1").arg(qRound(look.gaugeMax))
                                 : trMonitor("档位"),
             qRound(h * 0.14), false, ink, Qt::AlignLeft | Qt::AlignVCenter);
    const QRectF window(panel.left() + w * 0.06, panel.top() + h * 0.28, w * 0.58, h * 0.6);
    painter->setPen(QPen(ui::SymbolColors::bezel(look.onDark), pen));
    painter->setBrush(ui::SymbolColors::ledFace());
    painter->drawRoundedRect(window, h * 0.05, h * 0.05);
    QString text = look.text;
    if (text.isEmpty()) {
        text = look.gaugeHasValue ? QString::number(qRound(look.gaugeValue)) : QStringLiteral("--");
    }
    drawText(painter, window, text, qRound(h * 0.42), true,
             look.gaugeHasValue ? ui::SymbolColors::ledOn() : ui::SymbolColors::ledOff().lighter(250));
    const bool rising = look.gaugeHasAux && look.gaugeAux > 0.0;
    const bool lowering = look.gaugeHasAux && look.gaugeAux < 0.0;
    const qreal ax = panel.left() + w * 0.81;
    const qreal half = w * 0.09;
    QPolygonF up;
    up << QPointF(ax, panel.top() + h * 0.3) << QPointF(ax + half, panel.top() + h * 0.52)
       << QPointF(ax - half, panel.top() + h * 0.52);
    QPolygonF down;
    down << QPointF(ax, panel.bottom() - h * 0.08) << QPointF(ax + half, panel.bottom() - h * 0.3)
         << QPointF(ax - half, panel.bottom() - h * 0.3);
    painter->setPen(Qt::NoPen);
    painter->setBrush(rising ? ui::SymbolColors::closed() : dimInk(look));
    painter->drawPolygon(up);
    painter->setBrush(lowering ? ui::SymbolColors::open() : dimInk(look));
    painter->drawPolygon(down);
}

}  // namespace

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
