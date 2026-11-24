#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"
#include "symbol_text.h"

#include <QBrush>
#include <QColor>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QString>

namespace arp {
namespace symbols {
namespace detail {

/*
 * 标注型图元（远方就地、网络状态、遥测显示、遥控、遥调）。按实际矩形画，圆不随图元拉伸变椭圆。
 * 远方就地是正方形面板上的圆形旋钮，网络状态是一个网口（用户 2026-11-17），遥测显示是数码管读数，
 * 遥控是面板上合（红）分（绿）两个凸起方键，遥调是数码管设定值窗加升降键。
 */

namespace {

struct MarkColors {
    QColor ink;
    QColor reverse;
    QColor panel;
    QColor bezel;
    bool onDark;
};

MarkColors markColors(bool onDark)
{
    MarkColors colors;
    colors.ink = ui::SymbolColors::ink(onDark);
    colors.reverse = ui::SymbolColors::ink(!onDark);
    colors.panel = ui::SymbolColors::panel(onDark);
    colors.bezel = ui::SymbolColors::bezel(onDark);
    colors.onDark = onDark;
    return colors;
}

// 线宽随图元大小，1 到 2.4 像素。
qreal markWeight(const QRectF &rect)
{
    return qBound<qreal>(1.0, qMin(rect.width(), rect.height()) / 18.0, 2.4);
}

QPen markPen(const QRectF &rect, const QColor &color, qreal scale = 1.0)
{
    QPen pen(color, markWeight(rect) * scale);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::RoundCap);
    return pen;
}

QRectF square(const QPointF &center, qreal side)
{
    return QRectF(center.x() - side / 2.0, center.y() - side / 2.0, side, side);
}

/* 远方就地：正方形面板上一个圆形旋钮（用户 2026-11-17）。旋钮上一根握柄，尖头指向面板左上的「远」
 * 或右上的「就」；合为远方、分为就地，不定时握柄竖直；未接数据时指向远方。 */
void paintRemoteLocal(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const qreal w = markWeight(rect);
    const qreal plateSide = qMin(rect.width(), rect.height()) - w;
    const QRectF plate = square(rect.center(), plateSide);
    painter->setPen(markPen(rect, c.ink));
    painter->setBrush(c.panel);
    painter->drawRoundedRect(plate, plateSide * 0.1, plateSide * 0.1);
    const qreal side = plateSide * 0.62;
    const QPointF center(plate.center().x(), plate.bottom() - plateSide * 0.06 - side / 2.0);
    painter->setPen(markPen(rect, c.bezel, 1.1));
    painter->setBrush(c.reverse);
    painter->drawEllipse(square(center, side));
    qreal angle = -45.0;
    if (state == SymbolState::Open) {
        angle = 45.0;
    } else if (state == SymbolState::Indeterminate) {
        angle = 0.0;
    }
    painter->save();
    painter->translate(center);
    painter->rotate(angle);
    // 握柄：指向的一头是尖头，尾端圆头，一眼看出指向。
    const qreal grip = side * 0.26;
    QPainterPath handle;
    handle.moveTo(0.0, -side * 0.46);
    handle.lineTo(grip / 2.0, -side * 0.24);
    handle.lineTo(grip / 2.0, side * 0.30);
    handle.arcTo(QRectF(-grip / 2.0, side * 0.30 - grip / 2.0, grip, grip), 0.0, -180.0);
    handle.lineTo(-grip / 2.0, -side * 0.24);
    handle.closeSubpath();
    painter->setPen(Qt::NoPen);
    painter->setBrush(c.ink);
    painter->drawPath(handle);
    painter->restore();
    const qreal label = plateSide * 0.3;
    if (label >= 4.0) {
        drawCenterLabel(painter, QRectF(plate.left() + plateSide * 0.03, plate.top() + plateSide * 0.03, label, label),
                        QString::fromUtf8("远"), c.ink);
        drawCenterLabel(painter,
                        QRectF(plate.right() - plateSide * 0.03 - label, plate.top() + plateSide * 0.03, label, label),
                        QString::fromUtf8("就"), c.ink);
    }
}

/* 网络（通讯）状态：一个网口（用户 2026-11-17「改为单网口图标」）。方形壳，里面是带卡口的插孔和
 * 八根铜色针脚，上沿两个指示灯：连通（合或未接数据）绿、断开（分）红、不定品红。 */
void paintNetStatus(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const qreal w = markWeight(rect);
    const qreal side = qMin(rect.width(), rect.height()) - w;
    const QRectF shell = square(rect.center(), side);
    painter->setPen(markPen(rect, c.ink));
    painter->setBrush(c.panel);
    painter->drawRoundedRect(shell, side * 0.08, side * 0.08);
    // 插孔：上宽下窄，下沿中间凸出一块卡口。
    const auto at = [&shell](qreal fx, qreal fy) {
        return QPointF(shell.left() + shell.width() * fx, shell.top() + shell.height() * fy);
    };
    QPolygonF jack;
    jack << at(0.18, 0.34) << at(0.82, 0.34) << at(0.82, 0.72) << at(0.66, 0.72) << at(0.66, 0.86)
         << at(0.34, 0.86) << at(0.34, 0.72) << at(0.18, 0.72);
    painter->setPen(markPen(rect, c.ink, 0.8));
    painter->setBrush(c.reverse);
    painter->drawPolygon(jack);
    painter->setPen(QPen(ui::SymbolColors::brass(), qMax<qreal>(1.0, side * 0.035), Qt::SolidLine, Qt::FlatCap));
    for (int i = 0; i < 8; ++i) {
        const qreal fx = 0.26 + 0.48 * i / 7.0;
        painter->drawLine(at(fx, 0.36), at(fx, 0.48));
    }
    QColor led = ui::SymbolColors::open();
    if (state == SymbolState::Open) {
        led = ui::SymbolColors::closed();
    } else if (state == SymbolState::Indeterminate) {
        led = ui::SymbolColors::indeterminate();
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(led);
    const qreal dot = side * 0.14;
    painter->drawRect(QRectF(at(0.14, 0.10), QSizeF(dot, dot * 0.8)));
    painter->drawRect(QRectF(at(0.86, 0.10) - QPointF(dot, 0.0), QSizeF(dot, dot * 0.8)));
}

/* 凸起的按键面：上亮下暗的竖向渐变，外圈一道深色边，像面板上压得下去的键。 */
QBrush raisedBrush(const QRectF &rect, const QColor &base)
{
    QLinearGradient gradient(rect.topLeft(), rect.bottomLeft());
    gradient.setColorAt(0.0, base.lighter(150));
    gradient.setColorAt(0.45, base);
    gradient.setColorAt(1.0, base.darker(135));
    return QBrush(gradient);
}

/* 四遥标注共用的底板：圆角面板，外框用墨色细线，图元在黑底、白底上都看得出边界。 */
QRectF paintMarkPlate(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const qreal w = markWeight(rect);
    const QRectF plate = rect.adjusted(w * 0.5, w * 0.5, -w * 0.5, -w * 0.5);
    const qreal radius = qMin(plate.width(), plate.height()) * 0.16;
    painter->setPen(markPen(rect, c.bezel, 0.9));
    painter->setBrush(c.panel);
    painter->drawRoundedRect(plate, radius, radius);
    return plate;
}

/* 凹进去的数码管窗：黑底，上沿一道暗线、下沿一道亮线，看起来嵌在面板里。 */
void paintLedWindow(QPainter *painter, const QRectF &window)
{
    const qreal radius = qMin(window.width(), window.height()) * 0.14;
    // 窗框一道灰边：黑底画面上面板也是深色，没有这道边数码管窗就和面板糊成一片。
    painter->setPen(QPen(QColor(0x6a, 0x72, 0x7e), qMax<qreal>(0.6, window.height() * 0.04)));
    painter->setBrush(ui::SymbolColors::ledFace());
    painter->drawRoundedRect(window, radius, radius);
    const qreal line = qMax<qreal>(0.6, window.height() * 0.05);
    painter->setPen(QPen(QColor(0, 0, 0, 160), line));
    painter->drawLine(QPointF(window.left() + radius, window.top() + line / 2.0),
                      QPointF(window.right() - radius, window.top() + line / 2.0));
    painter->setPen(QPen(QColor(255, 255, 255, 70), line));
    painter->drawLine(QPointF(window.left() + radius, window.bottom() - line / 2.0),
                      QPointF(window.right() - radius, window.bottom() - line / 2.0));
}

/* 遥测显示：面板上嵌一个黑底数码管窗，示意读数 0.00（暗段可见，一眼认出是数码管）；右侧一盏小品质灯，
 * 正常为绿。运行时数值由标注写在旁边（sld-runtime 第 5 节）。 */
void paintAnalogDisplay(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal inset = qMin(plate.width(), plate.height()) * 0.14;
    const QRectF window = plate.adjusted(inset, inset, -inset, -inset);
    paintLedWindow(painter, window);
    const qreal dot = qMax<qreal>(1.5, window.height() * 0.18);
    const qreal pad = window.height() * 0.18;
    const QRectF digits(window.left() + pad, window.top() + pad,
                        window.width() - pad * 2.5 - dot, window.height() - pad * 2.0);
    drawSevenSegment(painter, digits, QStringLiteral("0.00"), ui::SymbolColors::ledOn(),
                     ui::SymbolColors::ledOff());
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::open());
    painter->drawEllipse(QRectF(window.right() - pad * 0.7 - dot, window.top() + pad * 0.7, dot, dot));
}

/* 遥控：面板上左右两个圆角方键，左红「合」、右绿「分」，键面上亮下暗像凸起的按钮，白色粗体字。
 * 只画形状，不执行（用户 2026-11-23「四遥三个图元需要优化显示」：原来是两个小圆钮）。 */
void paintRemoteControl(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal gap = qMin(plate.width(), plate.height()) * 0.12;
    const qreal keyW = (plate.width() - gap * 3.0) / 2.0;
    const qreal keyH = plate.height() - gap * 2.0;
    const QColor fills[] = {ui::SymbolColors::closed(), ui::SymbolColors::open()};
    const char *labels[] = {"合", "分"};
    for (int i = 0; i < 2; ++i) {
        const QRectF key(plate.left() + gap + i * (keyW + gap), plate.top() + gap, keyW, keyH);
        const qreal radius = qMin(key.width(), key.height()) * 0.2;
        painter->setPen(markPen(rect, fills[i].darker(170), 0.7));
        painter->setBrush(raisedBrush(key, fills[i]));
        painter->drawRoundedRect(key, radius, radius);
        const qreal m = qMin(key.width(), key.height()) * 0.14;
        drawCenterLabel(painter, key.adjusted(m, m, -m, -m), QString::fromUtf8(labels[i]),
                        i == 0 ? QColor(Qt::white) : QColor(0x10, 0x30, 0x10));
    }
}

/* 遥调：面板左边是数码管设定值窗（示意 0.00），右边上下两个凸起的升、降键，键上实心三角。
 * 与遥测显示的区别一眼看得出：带升降键（用户 2026-11-23）。 */
void paintSetpoint(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const QRectF plate = paintMarkPlate(painter, rect, c);
    const qreal gap = qMin(plate.width(), plate.height()) * 0.12;
    const qreal keyW = qMin(plate.height() * 0.55, plate.width() * 0.27);
    const QRectF window(plate.left() + gap, plate.top() + gap, plate.width() - keyW - gap * 3.0,
                        plate.height() - gap * 2.0);
    paintLedWindow(painter, window);
    const qreal pad = window.height() * 0.14;
    drawSevenSegment(painter, window.adjusted(pad, pad, -pad, -pad), QStringLiteral("0.00"),
                     ui::SymbolColors::ledOn(), ui::SymbolColors::ledOff());
    const qreal keyH = (plate.height() - gap * 2.0 - gap * 0.6) / 2.0;
    const QColor keyBase = c.onDark ? QColor(0x5a, 0x62, 0x6e) : QColor(0xd8, 0xdc, 0xe2);
    const QColor arrow = c.onDark ? QColor(0xf0, 0xf0, 0xf0) : QColor(0x20, 0x20, 0x20);
    for (int i = 0; i < 2; ++i) {
        const QRectF key(window.right() + gap, plate.top() + gap + i * (keyH + gap * 0.6), keyW, keyH);
        const qreal radius = qMin(key.width(), key.height()) * 0.22;
        painter->setPen(markPen(rect, keyBase.darker(170), 0.6));
        painter->setBrush(raisedBrush(key, keyBase));
        painter->drawRoundedRect(key, radius, radius);
        const qreal tw = key.width() * 0.26;
        const qreal th = key.height() * 0.24;
        const QPointF mid = key.center();
        QPolygonF tri;
        if (i == 0) {
            tri << QPointF(mid.x(), mid.y() - th) << QPointF(mid.x() - tw, mid.y() + th)
                << QPointF(mid.x() + tw, mid.y() + th);
        } else {
            tri << QPointF(mid.x(), mid.y() + th) << QPointF(mid.x() - tw, mid.y() - th)
                << QPointF(mid.x() + tw, mid.y() - th);
        }
        painter->setPen(Qt::NoPen);
        painter->setBrush(arrow);
        painter->drawPolygon(tri);
    }
}

}  // namespace

void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, bool onDark, SymbolState state)
{
    if (painter == nullptr || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    const MarkColors c = markColors(onDark);
    painter->save();
    switch (kind) {
    case SymbolKindRemoteLocal:
        paintRemoteLocal(painter, rect, c, state);
        break;
    case SymbolKindNetStatus:
        paintNetStatus(painter, rect, c, state);
        break;
    case SymbolKindAnalogDisplay:
        paintAnalogDisplay(painter, rect, c);
        break;
    case SymbolKindRemoteControl:
        paintRemoteControl(painter, rect, c);
        break;
    case SymbolKindSetpoint:
        paintSetpoint(painter, rect, c);
        break;
    default:
        break;
    }
    painter->restore();
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
