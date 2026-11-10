#include "symbol_shapes.h"

#include "arp/ui/symbol_colors.h"
#include "symbol_text.h"

#include <QColor>
#include <QPainter>
#include <QPen>
#include <QPainterPath>
#include <QString>

namespace arp {
namespace symbols {
namespace detail {

namespace {

// 标注图元的两色：墨色画线，反色用于深色块上的字。
struct MarkColors {
    QColor ink;
    QColor reverse;
};

MarkColors markColors(bool onDark)
{
    MarkColors colors;
    colors.ink = ui::SymbolColors::ink(onDark);
    colors.reverse = ui::SymbolColors::ink(!onDark);
    return colors;
}

QPen markPen(const QRectF &rect, const QColor &color)
{
    qreal weight = qMin(rect.width(), rect.height()) / 12.0;
    if (weight < 1.0) {
        weight = 1.0;
    }
    if (weight > 2.4) {
        weight = 2.4;
    }
    QPen pen(color);
    pen.setWidthF(weight);
    pen.setJoinStyle(Qt::RoundJoin);
    pen.setCapStyle(Qt::FlatCap);
    return pen;
}

// 远方就地：左右两块，远为实心，就为空心。窄时字缩成一个字。
void paintRemoteLocal(QPainter *painter, const QRectF &badge, const MarkColors &c)
{
    const bool wide = badge.width() >= 48.0;
    const QString farText = QString::fromUtf8(wide ? "远方" : "远");
    const QString localText = QString::fromUtf8(wide ? "就地" : "就");
    qreal gap = badge.width() * 0.08;
    if (gap < 2.0) {
        gap = 2.0;
    }
    const qreal half = (badge.width() - gap) / 2.0;
    if (half < 2.0) {
        return;
    }
    const QRectF farBox(badge.left(), badge.top(), half, badge.height());
    const QRectF localBox(badge.left() + half + gap, badge.top(), half, badge.height());
    qreal radius = qMin(farBox.width(), farBox.height()) * 0.35;
    if (radius < 2.0) {
        radius = 2.0;
    }
    painter->setPen(markPen(badge, c.ink));
    painter->setBrush(c.ink);
    painter->drawRoundedRect(farBox, radius, radius);
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(localBox, radius, radius);
    drawCenterLabel(painter, farBox.adjusted(1.0, 1.0, -1.0, -1.0), farText, c.reverse);
    drawCenterLabel(painter, localBox.adjusted(1.0, 1.0, -1.0, -1.0), localText, c.ink);
}

// 网络状态：一段线路、断口和指示灯，下方两个字分别是断线与正常。
void paintNetStatus(QPainter *painter, const QRectF &badge, const MarkColors &c)
{
    painter->setPen(markPen(badge, c.ink));
    painter->setBrush(Qt::NoBrush);
    const qreal y = badge.top() + qMax(1.5, badge.height() * 0.20);
    const qreal left = badge.left();
    const qreal span = badge.width();
    painter->drawLine(QPointF(left, y), QPointF(left + span * 0.34, y));
    painter->drawLine(QPointF(left + span * 0.48, y), QPointF(left + span * 0.76, y));
    const qreal amp = qMax(1.5, badge.height() * 0.12);
    painter->drawLine(QPointF(left + span * 0.36, y - amp), QPointF(left + span * 0.46, y + amp));
    qreal lamp = qMin(badge.height() * 0.28, span * 0.12);
    if (lamp < 3.0) {
        lamp = 3.0;
    }
    const QRectF bulb(left + span * 0.82, y - lamp / 2.0, lamp, lamp);
    painter->setBrush(c.ink);
    painter->drawEllipse(bulb);
    painter->setBrush(Qt::NoBrush);
    const bool wide = badge.width() >= 48.0;
    const QRectF textRow(badge.left(), badge.top() + badge.height() * 0.42, badge.width(), badge.height() * 0.56);
    const qreal half = textRow.width() * 0.5;
    drawCenterLabel(painter, QRectF(textRow.left(), textRow.top(), half, textRow.height()),
                    QString::fromUtf8(wide ? "断线" : "断"), c.ink);
    drawCenterLabel(painter, QRectF(textRow.left() + half, textRow.top(), half, textRow.height()),
                    QString::fromUtf8(wide ? "正常" : "常"), c.ink);
}

// 遥测显示：一条数值条加一个数值框。
void paintAnalogDisplay(QPainter *painter, const QRectF &mark, const MarkColors &c)
{
    painter->setPen(markPen(mark, c.ink));
    painter->setBrush(Qt::NoBrush);
    qreal tagW = mark.height();
    if (tagW > mark.width() * 0.30) {
        tagW = mark.width() * 0.30;
    }
    if (tagW < 6.0) {
        tagW = mark.width() * 0.28;
    }
    const QRectF tag(mark.right() - tagW, mark.top(), tagW, mark.height());
    const qreal gap = qMax(2.0, mark.width() * 0.04);
    qreal barH = mark.height() * 0.18;
    if (barH < 2.0) {
        barH = 2.0;
    }
    const qreal barRight = tag.left() - gap;
    if (barRight > mark.left() + 2.0) {
        const QRectF bar(mark.left(), mark.center().y() - barH / 2.0, barRight - mark.left(), barH);
        painter->save();
        painter->setPen(Qt::NoPen);
        painter->setBrush(c.ink);
        painter->drawRect(bar);
        painter->restore();
    }
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(tag);
    drawCenterLabel(painter, tag.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("值"), c.ink);
}

// 遥控：左右两个按钮，合和分。只画形状，不执行。
void paintRemoteControl(QPainter *painter, const QRectF &badge, const MarkColors &c)
{
    qreal gap = badge.width() * 0.08;
    if (gap < 2.0) {
        gap = 2.0;
    }
    const qreal half = (badge.width() - gap) / 2.0;
    if (half < 2.0) {
        return;
    }
    const QRectF closeBox(badge.left(), badge.top(), half, badge.height());
    const QRectF openBox(badge.left() + half + gap, badge.top(), half, badge.height());
    painter->setPen(markPen(badge, c.ink));
    painter->setBrush(Qt::NoBrush);
    painter->drawRect(closeBox);
    painter->drawRect(openBox);
    drawCenterLabel(painter, closeBox.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("合"), c.ink);
    drawCenterLabel(painter, openBox.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("分"), c.ink);
}

// 遥调：一个设定标签。
void paintSetpoint(QPainter *painter, const QRectF &mark, const MarkColors &c)
{
    painter->setPen(markPen(mark, c.ink));
    painter->setBrush(Qt::NoBrush);
    qreal width = mark.width() * 0.70;
    if (width < 10.0) {
        width = mark.width();
    }
    const QRectF tag(mark.center().x() - width / 2.0, mark.top(), width, mark.height());
    qreal radius = qMin(tag.width(), tag.height()) * 0.22;
    if (radius < 1.5) {
        radius = 1.5;
    }
    painter->drawRoundedRect(tag, radius, radius);
    drawCenterLabel(painter, tag.adjusted(1.0, 1.0, -1.0, -1.0), QString::fromUtf8("设定"), c.ink);
}

} // namespace

void paintCatalogMark(QPainter *painter, SymbolKind kind, const QRectF &rect, bool onDark)
{
    if (painter == nullptr || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    const MarkColors c = markColors(onDark);
    switch (kind) {
    case SymbolKindRemoteLocal:
        paintRemoteLocal(painter, rect, c);
        break;
    case SymbolKindNetStatus:
        paintNetStatus(painter, rect, c);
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
}

} // namespace detail
} // namespace symbols
} // namespace arp
