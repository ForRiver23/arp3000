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
 * 远方就地是选择开关旋钮，网络状态是一块网卡（用户 2026-11-17），遥测显示是数码管读数，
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

/* 远方就地：选择开关。圆形旋钮上一根握柄，指向左上的「远」或右上的「就」；合为远方、分为就地，
 * 不定时握柄竖直；未接数据时指向远方。 */
void paintRemoteLocal(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const qreal side = qMin(rect.height() * 0.92, rect.width() * 0.56);
    const QPointF center(rect.center().x(), rect.bottom() - side / 2.0 - rect.height() * 0.02);
    const QRectF knob = square(center, side);
    painter->setPen(markPen(rect, c.bezel, 1.2));
    painter->setBrush(c.panel);
    painter->drawEllipse(knob);
    // 刻度：两档位置各一条短刻线。
    painter->setPen(markPen(rect, c.ink, 0.8));
    const qreal tick = side * 0.62;
    painter->drawLine(center + QPointF(-tick * 0.62, -tick * 0.62), center + QPointF(-tick * 0.8, -tick * 0.8));
    painter->drawLine(center + QPointF(tick * 0.62, -tick * 0.62), center + QPointF(tick * 0.8, -tick * 0.8));
    qreal angle = -45.0;
    if (state == SymbolState::Open) {
        angle = 45.0;
    } else if (state == SymbolState::Indeterminate) {
        angle = 0.0;
    }
    painter->save();
    painter->translate(center);
    painter->rotate(angle);
    // 握柄：指向的一头是尖头，尾端圆头短一截，一眼看出指向。
    const qreal grip = side * 0.26;
    QPainterPath handle;
    handle.moveTo(0.0, -side * 0.46);
    handle.lineTo(grip / 2.0, -side * 0.24);
    handle.lineTo(grip / 2.0, side * 0.24);
    handle.arcTo(QRectF(-grip / 2.0, side * 0.24 - grip / 2.0, grip, grip), 0.0, -180.0);
    handle.lineTo(-grip / 2.0, -side * 0.24);
    handle.closeSubpath();
    painter->setPen(markPen(rect, c.reverse, 0.6));
    painter->setBrush(c.ink);
    painter->drawPath(handle);
    painter->setPen(Qt::NoPen);
    painter->setBrush(c.reverse);
    painter->drawEllipse(QPointF(0.0, -side * 0.30), grip * 0.16, grip * 0.16);
    painter->restore();
    const qreal label = qMin(rect.height() * 0.42, (rect.width() - side) / 2.0);
    if (label >= 4.0) {
        drawCenterLabel(painter, QRectF(rect.left(), rect.top(), label, label), QString::fromUtf8("远"), c.ink);
        drawCenterLabel(painter, QRectF(rect.right() - label, rect.top(), label, label), QString::fromUtf8("就"),
                        c.ink);
    }
}

/* 网络（通讯）状态：一块网卡。左边金手指，右边挡板上一个网口，网口上方的指示灯连通（合或未接数据）
 * 为绿、断开（分）为红、不定为品红。 */
void paintNetStatus(QPainter *painter, const QRectF &rect, const MarkColors &c, SymbolState state)
{
    const QRectF area(rect.left(), rect.top() + rect.height() * 0.08, rect.width(), rect.height() * 0.84);
    const qreal w = markWeight(rect);
    const QRectF board(area.left() + area.width() * 0.04, area.top(), area.width() * 0.78, area.height() * 0.78);
    painter->setPen(markPen(rect, c.ink));
    painter->setBrush(c.panel);
    painter->drawRoundedRect(board, w * 1.2, w * 1.2);
    // 金手指：板子下沿一排铜色小片。
    painter->setPen(Qt::NoPen);
    painter->setBrush(ui::SymbolColors::brass());
    const int fingers = 6;
    const qreal span = board.width() * 0.56;
    const qreal pitch = span / fingers;
    for (int i = 0; i < fingers; ++i) {
        painter->drawRect(QRectF(board.left() + board.width() * 0.08 + pitch * i, board.bottom(), pitch * 0.62,
                                 area.height() * 0.16));
    }
    // 芯片。
    painter->setBrush(c.ink);
    const qreal chip = board.height() * 0.42;
    painter->drawRect(QRectF(board.left() + board.width() * 0.14, board.center().y() - chip / 2.0, chip, chip));
    // 挡板与网口。
    const QRectF bracket(board.right(), area.top() - area.height() * 0.04, area.width() * 0.08, area.height() * 1.08);
    painter->setBrush(c.bezel);
    painter->drawRect(bracket);
    const QRectF port(board.right() - board.width() * 0.34, board.top() + board.height() * 0.30,
                      board.width() * 0.30, board.height() * 0.56);
    painter->setPen(markPen(rect, c.ink, 0.8));
    painter->setBrush(c.reverse);
    painter->drawRect(port);
    painter->setBrush(c.ink);
    painter->setPen(Qt::NoPen);
    painter->drawRect(QRectF(port.center().x() - port.width() * 0.2, port.bottom() - port.height() * 0.3,
                             port.width() * 0.4, port.height() * 0.3));
    QColor led = ui::SymbolColors::open();
    if (state == SymbolState::Open) {
        led = ui::SymbolColors::closed();
    } else if (state == SymbolState::Indeterminate) {
        led = ui::SymbolColors::indeterminate();
    }
    const qreal dot = qMax<qreal>(2.0, port.width() * 0.22);
    painter->setBrush(led);
    painter->drawEllipse(QRectF(port.left(), port.top() - dot * 1.4, dot, dot));
    painter->drawEllipse(QRectF(port.right() - dot, port.top() - dot * 1.4, dot, dot));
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
