#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"
#include "seven_segment.h"
#include "symbol_text.h"

#include <QColor>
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
 * 遥控是合（红）分（绿）两个按钮，遥调是带升降键的设定框。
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

/* 遥测显示：黑底数码管读数，示意数字 0.00；运行时数值由标注写在旁边。 */
void paintAnalogDisplay(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const qreal w = markWeight(rect);
    const QRectF window = rect.adjusted(w * 0.5, rect.height() * 0.12, -w * 0.5, -rect.height() * 0.12);
    painter->setPen(markPen(rect, c.bezel, 0.8));
    painter->setBrush(ui::SymbolColors::ledFace());
    painter->drawRoundedRect(window, w * 1.2, w * 1.2);
    const qreal pad = window.height() * 0.2;
    drawSevenSegment(painter, window.adjusted(pad, pad, -pad, -pad), QStringLiteral("0.00"),
                     ui::SymbolColors::ledOn(), ui::SymbolColors::ledOff());
}

/* 遥控：合、分两个圆按钮，合红分绿，按钮上写字。只画形状，不执行。 */
void paintRemoteControl(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const qreal side = qMin(rect.height() * 0.9, rect.width() * 0.42);
    const QPointF left(rect.left() + rect.width() * 0.26, rect.center().y());
    const QPointF right(rect.left() + rect.width() * 0.74, rect.center().y());
    const QColor fills[] = {ui::SymbolColors::closed(), ui::SymbolColors::open()};
    const QPointF centers[] = {left, right};
    const char *labels[] = {"合", "分"};
    for (int i = 0; i < 2; ++i) {
        const QRectF button = square(centers[i], side);
        painter->setPen(markPen(rect, c.bezel, 1.3));
        painter->setBrush(fills[i]);
        painter->drawEllipse(button);
        const QRectF face = button.adjusted(side * 0.16, side * 0.16, -side * 0.16, -side * 0.16);
        drawCenterLabel(painter, face, QString::fromUtf8(labels[i]), ui::SymbolColors::ledFace());
    }
}

/* 遥调：设定框加右边的升、降两个键。 */
void paintSetpoint(QPainter *painter, const QRectF &rect, const MarkColors &c)
{
    const qreal w = markWeight(rect);
    const QRectF box = rect.adjusted(w * 0.5, rect.height() * 0.14, -w * 0.5, -rect.height() * 0.14);
    const qreal keys = qMin(box.height() * 0.8, box.width() * 0.3);
    const QRectF field(box.left(), box.top(), box.width() - keys - w * 1.5, box.height());
    painter->setPen(markPen(rect, c.ink));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(field, w * 1.2, w * 1.2);
    drawCenterLabel(painter, field.adjusted(w, w, -w, -w), QString::fromUtf8("设定"), c.ink);
    const QRectF pad(field.right() + w * 1.5, box.top(), keys, box.height());
    painter->setBrush(c.panel);
    painter->drawRoundedRect(pad, w, w);
    painter->drawLine(QPointF(pad.left(), pad.center().y()), QPointF(pad.right(), pad.center().y()));
    painter->setPen(Qt::NoPen);
    painter->setBrush(c.ink);
    const qreal tw = pad.width() * 0.26;
    const qreal th = pad.height() * 0.14;
    QPolygonF up;
    up << QPointF(pad.center().x(), pad.top() + pad.height() * 0.25 - th)
       << QPointF(pad.center().x() - tw, pad.top() + pad.height() * 0.25 + th)
       << QPointF(pad.center().x() + tw, pad.top() + pad.height() * 0.25 + th);
    QPolygonF down;
    down << QPointF(pad.center().x(), pad.bottom() - pad.height() * 0.25 + th)
         << QPointF(pad.center().x() - tw, pad.bottom() - pad.height() * 0.25 - th)
         << QPointF(pad.center().x() + tw, pad.bottom() - pad.height() * 0.25 - th);
    painter->drawPolygon(up);
    painter->drawPolygon(down);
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
