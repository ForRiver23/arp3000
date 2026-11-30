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
// 储能 SOC 低于这些百分数时电池画黄、画红。
const double kSocLow = 20.0;
const double kSocEmpty = 10.0;
// 储能充放电功率的绝对值小于它算待机。
const double kIdlePower = 1e-6;
// 日照没给量程时按这个辐照度（W/m²）算满。
const double kDefaultIrradianceMax = 1200.0;

QString trGauge(const char *text)
{
    return QCoreApplication::translate("arp::symbols::SymbolRenderer", text);
}

QColor dimInk(const SymbolLook &look)
{
    QColor color = ui::SymbolColors::ink(look.onDark);
    color.setAlphaF(0.35);
    return color;
}

/* 主值的字：给了就用；有值没字时按两位小数；没值写 --。 */
QString valueText(const SymbolLook &look)
{
    if (!look.text.isEmpty()) {
        return look.text;
    }
    return look.gaugeHasValue ? QString::number(look.gaugeValue, 'f', 2) : QStringLiteral("--");
}

QString auxText(const SymbolLook &look)
{
    if (!look.subText.isEmpty()) {
        return look.subText;
    }
    return look.gaugeHasAux ? QString::number(look.gaugeAux, 'f', 2) : QString();
}

void drawLine(QPainter *painter, const QRectF &box, const QString &text, int pixel, bool bold,
              const QColor &color)
{
    if (text.isEmpty() || box.width() <= 0.0) {
        return;
    }
    // 从画笔的字体出发（图元样式的字体、粗体、斜体），画完换回来，下一行仍从它出发。
    // 放不下先缩字号（最多缩到六成、不小于 7 像素），再放不下才省略：Linux 上的字体比 Windows 宽，
    // 「43.88 MW」这样的值不能被截成「43.88 …」（2026-11-30 Debian 实机截图）。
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
    painter->drawText(box, Qt::AlignCenter, metrics.elidedText(text, Qt::ElideRight, box.width()));
    painter->restore();
}

/* 占量程的比例，0～1；没有量程或没值时返回 -1（不画比例）。 */
qreal ratioOf(const SymbolLook &look, double max)
{
    if (!look.gaugeHasValue || max <= 0.0) {
        return -1.0;
    }
    return qBound(0.0, look.gaugeValue / max, 1.0);
}

/* 横的比例条：暗色底，按比例填绿，右边写百分数。 */
void drawBar(QPainter *painter, const QRectF &box, qreal ratio, const SymbolLook &look, int pixel)
{
    if (ratio < 0.0) {
        return;
    }
    const QString percent = QStringLiteral("%1%").arg(qRound(ratio * 100.0));
    QFont font = painter->font();
    font.setPixelSize(qMax(5, pixel));
    const qreal textWidth =
        QFontMetricsF(font).horizontalAdvance(QStringLiteral("100%")) + pixel * 0.4;
    const QRectF track(box.left(), box.top(), box.width() - textWidth, box.height());
    painter->setPen(Qt::NoPen);
    painter->setBrush(dimInk(look));
    painter->drawRoundedRect(track, box.height() / 2.0, box.height() / 2.0);
    painter->setBrush(ui::SymbolColors::open());
    painter->drawRoundedRect(
        QRectF(track.left(), track.top(), track.width() * ratio, track.height()),
        box.height() / 2.0, box.height() / 2.0);
    painter->save();
    painter->setFont(font);
    painter->setPen(ui::SymbolColors::ink(look.onDark));
    painter->drawText(QRectF(track.right(), box.top() - pixel, textWidth, box.height() + pixel * 2),
                      Qt::AlignRight | Qt::AlignVCenter, percent);
    painter->restore();
}

/* 储能 SOC：竖放的电池，按 SOC 从下往上填（低于 20% 黄、低于 10% 红，其余绿），四格分隔线；
 * 充电时电池里画闪电。下面写「SOC 值」和充放电状态（功率为负是充电、为正是放电，接近 0 是待机，
 * 按发电为正的习惯，待现场确认）。 */
void paintStorageSoc(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal pen = qMax<qreal>(1.0, h * 0.016);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const QRectF body(rect.left() + w * 0.24, rect.top() + h * 0.1, w * 0.52, h * 0.56);
    const QRectF cap(body.center().x() - body.width() * 0.18, body.top() - h * 0.045,
                     body.width() * 0.36, h * 0.045);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink);
    painter->drawRect(cap);
    const qreal ratio = look.gaugeHasValue ? qBound(0.0, look.gaugeValue / 100.0, 1.0) : 0.0;
    const QRectF inner = body.adjusted(pen * 2.0, pen * 2.0, -pen * 2.0, -pen * 2.0);
    if (ratio > 0.0) {
        QColor fill = ui::SymbolColors::open();
        if (look.gaugeValue < kSocEmpty) {
            fill = ui::SymbolColors::closed();
        } else if (look.gaugeValue < kSocLow) {
            fill = ui::SymbolColors::maintenanceTag();
        }
        painter->setBrush(fill);
        painter->drawRect(QRectF(inner.left(), inner.bottom() - inner.height() * ratio,
                                 inner.width(), inner.height() * ratio));
    }
    painter->setPen(QPen(ui::SymbolColors::panel(look.onDark), pen));
    for (int i = 1; i < 4; ++i) {
        const qreal y = inner.bottom() - inner.height() * i / 4.0;
        painter->drawLine(QPointF(inner.left(), y), QPointF(inner.right(), y));
    }
    painter->setPen(QPen(ink, pen * 1.6));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(body, pen * 2.0, pen * 2.0);
    const bool charging = look.gaugeHasAux && look.gaugeAux < -kIdlePower;
    if (charging) {
        const QPointF c = body.center();
        const qreal s = body.width() * 0.22;
        QPolygonF bolt;
        bolt << QPointF(c.x() + s * 0.2, c.y() - s * 1.4)
             << QPointF(c.x() - s * 0.7, c.y() + s * 0.15)
             << QPointF(c.x() - s * 0.05, c.y() + s * 0.15)
             << QPointF(c.x() - s * 0.25, c.y() + s * 1.4)
             << QPointF(c.x() + s * 0.7, c.y() - s * 0.15)
             << QPointF(c.x() + s * 0.05, c.y() - s * 0.15);
        painter->setPen(QPen(ui::SymbolColors::panel(look.onDark), pen * 0.8));
        painter->setBrush(ui::SymbolColors::maintenanceTag());
        painter->drawPolygon(bolt);
    }
    const int pixel = qRound(h * 0.1);
    drawLine(painter, QRectF(rect.left(), body.bottom() + h * 0.03, w, h * 0.13),
             trGauge("SOC %1").arg(valueText(look)), pixel, true, ink);
    if (look.gaugeHasAux || !look.subText.isEmpty()) {
        QString state = trGauge("待机");
        // 充电时功率是负数，字里去掉负号，方向由「充电」两个字说明。
        QString power = auxText(look);
        if (power.startsWith(QLatin1Char('-'))) {
            power.remove(0, 1);
        }
        if (look.gaugeAux < -kIdlePower) {
            state = trGauge("充电 %1").arg(power);
        } else if (look.gaugeAux > kIdlePower) {
            state = trGauge("放电 %1").arg(power);
        }
        drawLine(painter, QRectF(rect.left(), body.bottom() + h * 0.16, w, h * 0.12), state,
                 qRound(h * 0.085), false, ink);
    }
}

/* 光伏出力：左上一块光伏板加太阳，右边写出力，下面一条占额定容量的比例条。 */
void paintPvOutput(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal pen = qMax<qreal>(1.0, h * 0.02);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const QRectF icon(rect.left() + w * 0.04, rect.top() + h * 0.08, w * 0.38, h * 0.6);
    // 太阳。
    const QPointF sun(icon.left() + icon.width() * 0.22, icon.top() + icon.height() * 0.2);
    const qreal r = icon.height() * 0.12;
    painter->setPen(QPen(ui::SymbolColors::maintenanceTag(), pen));
    painter->setBrush(ui::SymbolColors::maintenanceTag());
    painter->drawEllipse(sun, r, r);
    for (int i = 0; i < 8; ++i) {
        const qreal a = i * kPi / 4.0;
        painter->drawLine(QPointF(sun.x() + qCos(a) * r * 1.4, sun.y() + qSin(a) * r * 1.4),
                          QPointF(sun.x() + qCos(a) * r * 2.0, sun.y() + qSin(a) * r * 2.0));
    }
    // 斜放的光伏板，3×2 格。
    const auto at = [&icon](qreal fx, qreal fy) {
        return QPointF(icon.left() + icon.width() * fx, icon.top() + icon.height() * fy);
    };
    QPolygonF panel;
    panel << at(0.3, 0.42) << at(1.0, 0.42) << at(0.82, 1.0) << at(0.06, 1.0);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(ui::SymbolColors::gaugeAccent().darker(260));
    painter->drawPolygon(panel);
    for (int i = 1; i < 3; ++i) {
        const qreal t = i / 3.0;
        painter->drawLine(at(0.3 + 0.7 * t, 0.42), at(0.06 + 0.76 * t, 1.0));
    }
    painter->drawLine(at(0.18, 0.71), at(0.91, 0.71));
    // 出力和比例。
    const QRectF text(icon.right() + w * 0.03, rect.top() + h * 0.1,
                      rect.right() - icon.right() - w * 0.05, h * 0.56);
    drawLine(painter, text, valueText(look), qRound(h * 0.17), true, ink);
    drawBar(painter, QRectF(rect.left() + w * 0.06, rect.top() + h * 0.8, w * 0.88, h * 0.08),
            ratioOf(look, look.gaugeMax), look, qRound(h * 0.11));
}

/* 风机出力：塔筒、轮毂和三片叶片（运行时按出力转动，转角 animAngle），下面写出力和比例条。 */
void paintWindOutput(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal pen = qMax<qreal>(1.0, h * 0.014);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const QPointF hub(rect.left() + w * 0.5, rect.top() + h * 0.3);
    const qreal blade = qMin(w * 0.42, h * 0.26);
    QPolygonF tower;
    tower << QPointF(hub.x() - w * 0.025, hub.y()) << QPointF(hub.x() + w * 0.025, hub.y())
          << QPointF(hub.x() + w * 0.05, rect.top() + h * 0.66)
          << QPointF(hub.x() - w * 0.05, rect.top() + h * 0.66);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(dimInk(look));
    painter->drawPolygon(tower);
    painter->setBrush(ink);
    for (int i = 0; i < 3; ++i) {
        const qreal a = qDegreesToRadians(look.animAngle + i * 120.0 - 90.0);
        const QPointF dir(qCos(a), qSin(a));
        const QPointF side(-dir.y(), dir.x());
        QPolygonF wing;
        wing << hub + side * blade * 0.07 << hub + dir * blade * 0.35 + side * blade * 0.11
             << hub + dir * blade << hub - side * blade * 0.02;
        painter->drawPolygon(wing);
    }
    painter->setBrush(ui::SymbolColors::panel(look.onDark));
    painter->drawEllipse(hub, blade * 0.09, blade * 0.09);
    drawLine(painter, QRectF(rect.left(), rect.top() + h * 0.68, w, h * 0.14), valueText(look),
             qRound(h * 0.1), true, ink);
    drawBar(painter, QRectF(rect.left() + w * 0.08, rect.top() + h * 0.86, w * 0.84, h * 0.055),
            ratioOf(look, look.gaugeMax), look, qRound(h * 0.075));
}

/* 风向角度（从正北顺时针，风吹来的方向）对应的八方位名。 */
QString directionName(double degrees)
{
    static const char *const names[] = {
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "北风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "东北风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "东风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "东南风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "南风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "西南风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "西风"),
        QT_TRANSLATE_NOOP("arp::symbols::SymbolRenderer", "西北风")};
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    return trGauge(names[static_cast<int>((d + 22.5) / 45.0) % 8]);
}

/* 风向：罗盘（北、东、南、西和八个刻度），箭头从风吹来的方向指向下风，下面写方位名和角度、风速。 */
void paintWindDirection(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal pen = qMax<qreal>(1.0, h * 0.012);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const qreal radius = qMin(w * 0.42, h * 0.33);
    const QPointF c(rect.left() + w * 0.5, rect.top() + h * 0.06 + radius);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(c, radius, radius);
    for (int i = 0; i < 8; ++i) {
        const qreal a = qDegreesToRadians(i * 45.0 - 90.0);
        const qreal inner = i % 2 == 0 ? radius * 0.82 : radius * 0.9;
        painter->drawLine(QPointF(c.x() + qCos(a) * inner, c.y() + qSin(a) * inner),
                          QPointF(c.x() + qCos(a) * radius, c.y() + qSin(a) * radius));
    }
    QFont font = painter->font();
    font.setPixelSize(qMax(5, qRound(radius * 0.24)));
    painter->save();
    painter->setFont(font);
    const QString marks[4] = {trGauge("北"), trGauge("东"), trGauge("南"), trGauge("西")};
    for (int i = 0; i < 4; ++i) {
        const qreal a = qDegreesToRadians(i * 90.0 - 90.0);
        const QPointF at(c.x() + qCos(a) * radius * 0.62, c.y() + qSin(a) * radius * 0.62);
        const qreal box = radius * 0.4;
        painter->drawText(QRectF(at.x() - box / 2.0, at.y() - box / 2.0, box, box), Qt::AlignCenter,
                          marks[i]);
    }
    painter->restore();
    if (look.gaugeHasValue) {
        // 风从 θ 方向吹来：箭尾在 θ 一侧，箭头指向对面（下风）。
        const qreal a = qDegreesToRadians(look.gaugeValue - 90.0);
        const QPointF from(c.x() + qCos(a) * radius * 0.8, c.y() + qSin(a) * radius * 0.8);
        const QPointF to(c.x() - qCos(a) * radius * 0.8, c.y() - qSin(a) * radius * 0.8);
        const QPointF dir(-qCos(a), -qSin(a));
        const QPointF side(-dir.y(), dir.x());
        const QColor accent = ui::SymbolColors::gaugeAccent();
        painter->setPen(QPen(accent, pen * 2.2, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(from, to - dir * radius * 0.2);
        QPolygonF head;
        head << to << to - dir * radius * 0.3 + side * radius * 0.14
             << to - dir * radius * 0.3 - side * radius * 0.14;
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent);
        painter->drawPolygon(head);
        painter->drawEllipse(from, radius * 0.06, radius * 0.06);
    }
    const qreal below = c.y() + radius + h * 0.03;
    const QString heading =
        look.gaugeHasValue
            ? trGauge("%1 %2°").arg(directionName(look.gaugeValue)).arg(qRound(look.gaugeValue))
            : valueText(look);
    drawLine(painter, QRectF(rect.left(), below, w, h * 0.12), heading, qRound(h * 0.085), true,
             ink);
    const QString speed = auxText(look);
    if (!speed.isEmpty()) {
        drawLine(painter, QRectF(rect.left(), below + h * 0.12, w, h * 0.1),
                 trGauge("风速 %1").arg(speed), qRound(h * 0.075), false, ink);
    }
}

/* 日照：太阳越亮辐照度越高（按量程，没给量程按 1200 W/m²），右边写辐照度，下面比例条。 */
void paintIrradiance(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const qreal w = rect.width();
    const qreal h = rect.height();
    const qreal pen = qMax<qreal>(1.0, h * 0.02);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const double max = look.gaugeMax > 0.0 ? look.gaugeMax : kDefaultIrradianceMax;
    const qreal ratio = ratioOf(look, max);
    const QColor bright = ui::SymbolColors::maintenanceTag();
    const QColor dark = bright.darker(400);
    const qreal t = ratio < 0.0 ? 0.0 : ratio;
    const QColor fill(qRound(dark.red() + (bright.red() - dark.red()) * t),
                      qRound(dark.green() + (bright.green() - dark.green()) * t),
                      qRound(dark.blue() + (bright.blue() - dark.blue()) * t));
    const QPointF sun(rect.left() + w * 0.22, rect.top() + h * 0.36);
    const qreal r = qMin(w * 0.11, h * 0.15);
    painter->setPen(QPen(fill, pen * 1.4, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 12; ++i) {
        const qreal a = i * kPi / 6.0;
        const qreal outer = i % 2 == 0 ? r * 2.0 : r * 1.7;
        painter->drawLine(QPointF(sun.x() + qCos(a) * r * 1.35, sun.y() + qSin(a) * r * 1.35),
                          QPointF(sun.x() + qCos(a) * outer, sun.y() + qSin(a) * outer));
    }
    painter->setPen(QPen(ink, pen));
    painter->setBrush(fill);
    painter->drawEllipse(sun, r, r);
    const QRectF text(rect.left() + w * 0.46, rect.top() + h * 0.12, w * 0.52, h * 0.5);
    drawLine(painter, text, valueText(look), qRound(h * 0.16), true, ink);
    drawBar(painter, QRectF(rect.left() + w * 0.06, rect.top() + h * 0.8, w * 0.88, h * 0.08),
            ratio, look, qRound(h * 0.11));
}

}  // namespace

void paintGauge(QPainter *painter, SymbolKind kind, const QRectF &rect, const SymbolLook &look)
{
    switch (kind) {
    case SymbolKindStorageSoc:
        paintStorageSoc(painter, rect, look);
        break;
    case SymbolKindPvOutput:
        paintPvOutput(painter, rect, look);
        break;
    case SymbolKindWindOutput:
        paintWindOutput(painter, rect, look);
        break;
    case SymbolKindWindDirection:
        paintWindDirection(painter, rect, look);
        break;
    case SymbolKindIrradiance:
        paintIrradiance(painter, rect, look);
        break;
    default:
        paintMonitorGauge(painter, kind, rect, look);
        break;
    }
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
