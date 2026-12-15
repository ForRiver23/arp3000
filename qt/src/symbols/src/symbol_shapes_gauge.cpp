#include "symbol_shapes.h"

#include "arp/symbols/symbol_kind_info.h"
#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QLinearGradient>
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
// 储能 SOC 低于这个百分数时电池和读数换告警红。只这一档：黄色只表示检修（红绿黄白）。
const double kSocLow = 20.0;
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

/* 新能源动态元件的版面：上面是图形（art），下面一行读数（value），再下一行是副行（储能的充放电、
 * 风向的风速）或比例条（tail）。字号、条高按图元相对缺省尺寸的缩放（unit）定，缺省尺寸下五种
 * 元件的读数一样大；缺省高度一样的几种下沿对齐并排时，读数在同一条线上（用户 2026-12-04
 * 「储能风机测风塔光伏日照组件是否有迭代空间」，原来有的写在图右、有的写在图下，
 * 字号 15～19 像素）。 */
struct GaugeLayout
{
    QRectF art;
    QRectF value;
    QRectF tail;
    qreal unit;
    int valuePx;
    int tailPx;
};

GaugeLayout gaugeLayout(SymbolKind kind, const QRectF &rect)
{
    const QSizeF base = SymbolKindTable::info(kind).size;
    GaugeLayout layout;
    layout.unit = base.width() > 0.0 && base.height() > 0.0
                      ? qMin(rect.width() / base.width(), rect.height() / base.height())
                      : 1.0;
    const qreal u = layout.unit;
    layout.tail = QRectF(rect.left(), rect.bottom() - 20.0 * u, rect.width(), 17.0 * u);
    layout.value = QRectF(rect.left(), layout.tail.top() - 23.0 * u, rect.width(), 23.0 * u);
    layout.art = QRectF(rect.left(), rect.top() + 4.0 * u, rect.width(),
                        qMax<qreal>(0.0, layout.value.top() - rect.top() - 9.0 * u));
    layout.valuePx = qMax(6, qRound(16.0 * u));
    layout.tailPx = qMax(6, qRound(12.0 * u));
    return layout;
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

/* 比例条（版面的 tail 一行）：暗色底，按比例填运行绿（同四遥显示的表盘、棒图），右边写百分数。 */
void drawBar(QPainter *painter, const GaugeLayout &layout, qreal ratio, const SymbolLook &look)
{
    if (ratio < 0.0) {
        return;
    }
    const QRectF row = layout.tail.adjusted(layout.tail.width() * 0.06, 0.0,
                                            -layout.tail.width() * 0.06, 0.0);
    const QString percent = QStringLiteral("%1%").arg(qRound(ratio * 100.0));
    QFont font = painter->font();
    font.setPixelSize(layout.tailPx);
    const qreal textWidth =
        QFontMetricsF(font).horizontalAdvance(QStringLiteral("100%")) + layout.tailPx * 0.4;
    const qreal barH = qMax<qreal>(3.0, 7.0 * layout.unit);
    const QRectF track(row.left(), row.center().y() - barH / 2.0, row.width() - textWidth, barH);
    painter->setPen(Qt::NoPen);
    painter->setBrush(dimInk(look));
    painter->drawRoundedRect(track, barH / 2.0, barH / 2.0);
    painter->setBrush(ui::SymbolColors::open());
    painter->drawRoundedRect(
        QRectF(track.left(), track.top(), track.width() * ratio, track.height()), barH / 2.0,
        barH / 2.0);
    painter->save();
    painter->setFont(font);
    painter->setPen(ui::SymbolColors::ink(look.onDark));
    painter->drawText(QRectF(track.right(), row.top(), textWidth, row.height()),
                      Qt::AlignRight | Qt::AlignVCenter, percent);
    painter->restore();
}

/* 太阳：圆盘和八道光芒。strength 是强弱（0～1）：光芒随它变长，0 或没数据（负数）只画空心
 * 圆盘。光伏出力的图标按满画，日照按辐照度占量程画（原来日照按亮度画，中间值是发脏的土黄）。 */
void drawSun(QPainter *painter, const QPointF &center, qreal r, qreal strength, qreal pen)
{
    const QColor sun = ui::SymbolColors::sun();
    if (strength <= 0.0) {
        QColor dim = sun;
        dim.setAlphaF(0.5);
        painter->setPen(QPen(dim, pen));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(center, r, r);
        return;
    }
    const qreal reach = r * (1.35 + 0.7 * qMin<qreal>(strength, 1.0));
    painter->setPen(QPen(sun, pen * 1.4, Qt::SolidLine, Qt::RoundCap));
    for (int i = 0; i < 8; ++i) {
        const qreal a = i * kPi / 4.0;
        painter->drawLine(QPointF(center.x() + qCos(a) * r * 1.3, center.y() + qSin(a) * r * 1.3),
                          QPointF(center.x() + qCos(a) * reach, center.y() + qSin(a) * reach));
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(sun);
    painter->drawEllipse(center, r, r);
}

/* 储能充放电的人字箭头：三道，充电尖朝上往上走、放电尖朝下往下走，phase 0～1 走一格。落在电量上
 * 的画深色、落在空处的画电量色，两边都看得清（原来只有充电画闪电，放电什么都不画）。 */
void drawStorageFlow(QPainter *painter, const QRectF &inner, const QRectF &level, bool up,
                     qreal phase, const QColor &fill, const SymbolLook &look)
{
    const qreal step = inner.height() / 3.0;
    const qreal half = inner.width() * 0.2;
    const qreal rise = qMin(half * 0.6, step * 0.35);
    const qreal offset = up ? 1.0 - phase : phase;
    QPainterPath path;
    for (int i = -1; i <= 3; ++i) {
        const qreal y = inner.top() + step * (i + offset);
        const qreal cx = inner.center().x();
        if (up) {
            path.moveTo(cx - half, y + rise);
            path.lineTo(cx, y);
            path.lineTo(cx + half, y + rise);
        } else {
            path.moveTo(cx - half, y);
            path.lineTo(cx, y + rise);
            path.lineTo(cx + half, y);
        }
    }
    const QPen pen(fill, qMax<qreal>(1.2, inner.width() * 0.065), Qt::SolidLine, Qt::RoundCap,
                   Qt::RoundJoin);
    painter->save();
    painter->setBrush(Qt::NoBrush);
    painter->setClipRect(inner, Qt::IntersectClip);
    // 空处：电量色。
    QPainterPath empty;
    empty.addRect(inner);
    QPainterPath filled;
    filled.addRect(level);
    painter->save();
    painter->setClipPath(empty.subtracted(filled), Qt::IntersectClip);
    painter->setPen(pen);
    painter->drawPath(path);
    painter->restore();
    // 电量上：深色。
    if (!level.isEmpty()) {
        painter->setClipRect(level, Qt::IntersectClip);
        QPen dark = pen;
        dark.setColor(ui::SymbolColors::panel(look.onDark));
        painter->setPen(dark);
        painter->drawPath(path);
    }
    painter->restore();
}

/* 储能 SOC：竖放的电池，按 SOC 从下往上连续填运行绿，低于 20% 填告警红（读数也换红）；充电时
 * 人字箭头往上走、放电时往下走，运行画面按功率走（animAngle）。下面一行「SOC 值」，再下一行
 * 充放电状态（功率为负是充电、为正是放电，接近 0 是待机，按发电为正的习惯，待现场确认）。 */
void paintStorageSoc(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const GaugeLayout g = gaugeLayout(SymbolKindStorageSoc, rect);
    const qreal pen = qMax<qreal>(1.0, 2.0 * g.unit);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const qreal capH = g.art.height() * 0.06;
    const qreal bodyH = g.art.height() - capH;
    const qreal bodyW = qMin(g.art.width() * 0.6, bodyH * 0.58);
    const QRectF body(g.art.center().x() - bodyW / 2.0, g.art.top() + capH, bodyW, bodyH);
    painter->setPen(Qt::NoPen);
    painter->setBrush(ink);
    painter->drawRoundedRect(
        QRectF(body.center().x() - bodyW * 0.18, g.art.top(), bodyW * 0.36, capH + pen),
        pen, pen);
    const qreal ratio = look.gaugeHasValue ? qBound(0.0, look.gaugeValue / 100.0, 1.0) : 0.0;
    const bool low = look.gaugeHasValue && look.gaugeValue < kSocLow;
    const QColor fill = low ? ui::SymbolColors::closed() : ui::SymbolColors::open();
    const QRectF inner = body.adjusted(pen * 2.5, pen * 2.5, -pen * 2.5, -pen * 2.5);
    const QRectF level(inner.left(), inner.bottom() - inner.height() * ratio, inner.width(),
                       inner.height() * ratio);
    if (ratio > 0.0) {
        painter->setBrush(fill);
        painter->drawRect(level);
    }
    const bool charging = look.gaugeHasAux && look.gaugeAux < -kIdlePower;
    const bool discharging = look.gaugeHasAux && look.gaugeAux > kIdlePower;
    if (charging || discharging) {
        const qreal phase = std::fmod(look.animAngle / 360.0, 1.0);
        drawStorageFlow(painter, inner, ratio > 0.0 ? level : QRectF(), charging,
                        phase < 0.0 ? phase + 1.0 : phase, fill, look);
    }
    painter->setPen(QPen(ink, pen * 1.6));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(body, pen * 2.5, pen * 2.5);
    drawLine(painter, g.value,
             QCoreApplication::translate("arp::symbols::SymbolRenderer", "SOC %1")
                 .arg(valueText(look)),
             g.valuePx, true, low ? ui::SymbolColors::closed() : ink);
    if (look.gaugeHasAux || !look.subText.isEmpty()) {
        QString state = QCoreApplication::translate("arp::symbols::SymbolRenderer", "待机");
        // 充电时功率是负数，字里去掉负号，方向由「充电」两个字说明。
        QString power = auxText(look);
        if (power.startsWith(QLatin1Char('-'))) {
            power.remove(0, 1);
        }
        if (charging) {
            state = QCoreApplication::translate("arp::symbols::SymbolRenderer", "充电 %1")
                        .arg(power);
        } else if (discharging) {
            state = QCoreApplication::translate("arp::symbols::SymbolRenderer", "放电 %1")
                        .arg(power);
        }
        drawLine(painter, g.tail, state, g.tailPx, false, ink);
    }
}

/* 光伏出力：左上太阳（同日照的画法），右下斜放的 3×2 光伏板；有出力时板上一道光带从左往右扫，
 * 运行画面按出力走（animAngle）。下面一行出力，再下一行占额定容量的比例条。 */
void paintPvOutput(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const GaugeLayout g = gaugeLayout(SymbolKindPvOutput, rect);
    const qreal pen = qMax<qreal>(1.0, 1.6 * g.unit);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    // 图形按 1.6:1 摆在图形区中间。
    const qreal iconH = qMin(g.art.height(), g.art.width() / 1.6);
    QRectF icon(0.0, 0.0, iconH * 1.6, iconH);
    icon.moveCenter(g.art.center());
    const auto at = [&icon](qreal fx, qreal fy) {
        return QPointF(icon.left() + icon.width() * fx, icon.top() + icon.height() * fy);
    };
    drawSun(painter, at(0.2, 0.26), iconH * 0.13, 1.0, pen);
    QPolygonF panel;
    panel << at(0.36, 0.3) << at(1.0, 0.3) << at(0.86, 1.0) << at(0.18, 1.0);
    painter->setPen(QPen(ink, pen));
    painter->setBrush(ui::SymbolColors::gaugeAccent().darker(260));
    painter->drawPolygon(panel);
    for (int i = 1; i < 3; ++i) {
        const qreal t = i / 3.0;
        painter->drawLine(at(0.36 + 0.64 * t, 0.3), at(0.18 + 0.68 * t, 1.0));
    }
    painter->drawLine(at(0.27, 0.65), at(0.93, 0.65));
    if (look.gaugeHasValue && look.gaugeValue > 0.0) {
        // 光带：沿板面从左往右的一道亮，两边渐隐；按相位从板左边走到右边。
        qreal phase = std::fmod(look.animAngle / 360.0, 1.0);
        phase = phase < 0.0 ? phase + 1.0 : phase;
        const qreal p = -0.2 + 1.4 * phase;
        QLinearGradient band(at(0.18, 0.3), at(1.0, 1.0));
        QColor glow = ui::SymbolColors::ink(true);
        glow.setAlpha(0);
        band.setColorAt(0.0, glow);
        band.setColorAt(qBound<qreal>(0.0, p - 0.16, 1.0), glow);
        glow.setAlpha(110);
        band.setColorAt(qBound<qreal>(0.0, p, 1.0), glow);
        glow.setAlpha(0);
        band.setColorAt(qBound<qreal>(0.0, p + 0.16, 1.0), glow);
        band.setColorAt(1.0, glow);
        painter->setPen(Qt::NoPen);
        painter->setBrush(band);
        painter->drawPolygon(panel);
    }
    drawLine(painter, g.value, valueText(look), g.valuePx, true, ink);
    drawBar(painter, g, ratioOf(look, look.gaugeMax), look);
}

/* 风机出力：实心的塔筒、机舱、轮毂和三片叶片（运行时按出力转动，转角 animAngle），塔底一道地线。
 * 下面一行出力，再下一行比例条。原来塔筒是半透明的灰、没有机舱，轮毂是个黑点。 */
void paintWindOutput(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const GaugeLayout g = gaugeLayout(SymbolKindWindOutput, rect);
    const qreal pen = qMax<qreal>(1.0, 1.6 * g.unit);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const QColor body = look.onDark ? ink.darker(125) : ink.lighter(135);
    const qreal blade = qMin(g.art.width() * 0.42, g.art.height() * 0.4);
    const QPointF hub(g.art.center().x(), g.art.top() + blade);
    const qreal ground = g.art.bottom();
    const qreal span = ground - hub.y();
    QPolygonF tower;
    tower << QPointF(hub.x() - blade * 0.05, hub.y()) << QPointF(hub.x() + blade * 0.05, hub.y())
          << QPointF(hub.x() + blade * 0.1, ground) << QPointF(hub.x() - blade * 0.1, ground);
    painter->setPen(Qt::NoPen);
    painter->setBrush(body);
    painter->drawPolygon(tower);
    painter->setPen(QPen(body, pen, Qt::SolidLine, Qt::RoundCap));
    painter->drawLine(QPointF(hub.x() - span * 0.22, ground),
                      QPointF(hub.x() + span * 0.22, ground));
    // 机舱：轮毂后面一节圆角的舱体。
    painter->setPen(Qt::NoPen);
    painter->drawRoundedRect(QRectF(hub.x() - blade * 0.06, hub.y() - blade * 0.09, blade * 0.36,
                                    blade * 0.18),
                             blade * 0.06, blade * 0.06);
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
    painter->setPen(QPen(ui::SymbolColors::panel(look.onDark), qMax<qreal>(1.0, pen * 0.6)));
    painter->drawEllipse(hub, blade * 0.1, blade * 0.1);
    drawLine(painter, g.value, valueText(look), g.valuePx, true, ink);
    drawBar(painter, g, ratioOf(look, look.gaugeMax), look);
}

}  // namespace

/* 风向角度（从正北顺时针，风吹来的方向）对应的八方位名。NaN、±Inf（采集坏值）返回空串：
 * 直接转 int 会得到 INT_MIN，取模后是负下标，越界读。扇区号再钳到 0～7。 */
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
    if (!std::isfinite(degrees)) {
        return QString();
    }
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    const int sector = static_cast<int>((d + 22.5) / 45.0);
    return trGauge(names[((sector % 8) + 8) % 8]);
}

namespace {

/* 风向：罗盘（圆、八个刻度，北、东、南、西四个字靠外圈），淡蓝箭头从风吹来的方向指向下风。箭头
 * 只在半径一半以内，正北、正东这些风向也压不到方位字（原来箭头伸到八成半径，正好穿过字）。
 * 下面一行方位名和角度，再下一行风速。风向、日照是气象量，不画动画。 */
void paintWindDirection(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const GaugeLayout g = gaugeLayout(SymbolKindWindDirection, rect);
    const qreal pen = qMax<qreal>(1.0, 1.6 * g.unit);
    const QColor ink = ui::SymbolColors::ink(look.onDark);
    const qreal radius = qMin(g.art.width(), g.art.height()) * 0.48;
    const QPointF c = g.art.center();
    painter->setPen(QPen(ink, pen));
    painter->setBrush(Qt::NoBrush);
    painter->drawEllipse(c, radius, radius);
    for (int i = 0; i < 8; ++i) {
        const qreal a = qDegreesToRadians(i * 45.0 - 90.0);
        const qreal inner = i % 2 == 0 ? radius * 0.86 : radius * 0.92;
        painter->drawLine(QPointF(c.x() + qCos(a) * inner, c.y() + qSin(a) * inner),
                          QPointF(c.x() + qCos(a) * radius, c.y() + qSin(a) * radius));
    }
    QFont font = painter->font();
    font.setPixelSize(qMax(5, qRound(radius * 0.22)));
    painter->save();
    painter->setFont(font);
    const QString marks[4] = {
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "北"),
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "东"),
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "南"),
        QCoreApplication::translate("arp::symbols::SymbolRenderer", "西")};
    for (int i = 0; i < 4; ++i) {
        const qreal a = qDegreesToRadians(i * 90.0 - 90.0);
        const QPointF at(c.x() + qCos(a) * radius * 0.7, c.y() + qSin(a) * radius * 0.7);
        const qreal box = radius * 0.3;
        painter->drawText(QRectF(at.x() - box / 2.0, at.y() - box / 2.0, box, box), Qt::AlignCenter,
                          marks[i]);
    }
    painter->restore();
    // 坏值（NaN、±Inf）按没数据画：不画箭头，读数写 --。
    const bool known = look.gaugeHasValue && std::isfinite(look.gaugeValue);
    if (known) {
        // 风从 θ 方向吹来：箭尾在 θ 一侧，箭头指向对面（下风）。
        const qreal reach = radius * 0.46;
        const qreal a = qDegreesToRadians(look.gaugeValue - 90.0);
        const QPointF from(c.x() + qCos(a) * reach, c.y() + qSin(a) * reach);
        const QPointF to(c.x() - qCos(a) * reach, c.y() - qSin(a) * reach);
        const QPointF dir(-qCos(a), -qSin(a));
        const QPointF side(-dir.y(), dir.x());
        const QColor accent = ui::SymbolColors::gaugeAccent();
        painter->setPen(QPen(accent, pen * 2.2, Qt::SolidLine, Qt::RoundCap));
        painter->drawLine(from, to - dir * radius * 0.16);
        QPolygonF head;
        head << to << to - dir * radius * 0.24 + side * radius * 0.12
             << to - dir * radius * 0.24 - side * radius * 0.12;
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent);
        painter->drawPolygon(head);
        painter->drawEllipse(from, radius * 0.05, radius * 0.05);
    }
    const QString heading =
        known ? QCoreApplication::translate("arp::symbols::SymbolRenderer", "%1 %2°")
                    .arg(directionName(look.gaugeValue))
                    .arg(qRound(look.gaugeValue))
              : (look.text.isEmpty() ? QStringLiteral("--") : look.text);
    drawLine(painter, g.value, heading, g.valuePx, true, ink);
    const QString speed = auxText(look);
    if (!speed.isEmpty()) {
        drawLine(painter, g.tail,
                 QCoreApplication::translate("arp::symbols::SymbolRenderer", "风速 %1").arg(speed),
                 g.tailPx, false, ink);
    }
}

/* 日照：太阳，光芒随辐照度变长（按量程，没给量程按 1200 W/m²），没数据或为 0 只画空心圆盘。
 * 下面一行辐照度，再下一行比例条。 */
void paintIrradiance(QPainter *painter, const QRectF &rect, const SymbolLook &look)
{
    const GaugeLayout g = gaugeLayout(SymbolKindIrradiance, rect);
    const qreal pen = qMax<qreal>(1.0, 1.6 * g.unit);
    const double max = look.gaugeMax > 0.0 ? look.gaugeMax : kDefaultIrradianceMax;
    const qreal ratio = ratioOf(look, max);
    // 光芒最长到 2.05 倍半径，整个太阳放进图形区。
    const qreal r = qMin(g.art.width(), g.art.height()) / 4.2;
    drawSun(painter, g.art.center(), r, ratio, pen);
    drawLine(painter, g.value, valueText(look), g.valuePx, true,
             ui::SymbolColors::ink(look.onDark));
    drawBar(painter, g, ratio, look);
}

}  // namespace

qreal gaugeAnimationRate(SymbolKind kind, const SymbolLook &look)
{
    const double max = look.gaugeMax;
    switch (kind) {
    case SymbolKindWindOutput:
        // 每秒 0.15～0.75 圈，按出力占额定容量；没填额定容量 0.4 圈。
        if (!look.gaugeHasValue || look.gaugeValue <= 0.0) {
            return 0.0;
        }
        return max > 0.0 ? 0.15 + 0.6 * qMin(look.gaugeValue / max, 1.0) : 0.4;
    case SymbolKindStorageSoc: {
        // 人字箭头每秒走 0.3～1.5 格，按充放电功率占额定功率；没填额定功率 0.8 格。
        const double power = look.gaugeHasAux ? std::fabs(look.gaugeAux) : 0.0;
        if (power <= kIdlePower) {
            return 0.0;
        }
        return max > 0.0 ? 0.3 + 1.2 * qMin(power / max, 1.0) : 0.8;
    }
    case SymbolKindPvOutput:
        // 光带每秒扫 0.1～0.5 遍，按出力占额定容量；没填额定容量 0.25 遍。
        if (!look.gaugeHasValue || look.gaugeValue <= 0.0) {
            return 0.0;
        }
        return max > 0.0 ? 0.1 + 0.4 * qMin(look.gaugeValue / max, 1.0) : 0.25;
    default:
        break;
    }
    return monitorAnimationRate(kind, look);
}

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
