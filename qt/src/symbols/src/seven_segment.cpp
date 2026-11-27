#include "seven_segment.h"

#include <QPainter>
#include <QPolygonF>

namespace arp {
namespace symbols {
namespace detail {

namespace {

// 各字符占的宽度，按数字宽度的倍数。数字宽是高的一半。
const qreal kDigitAspect = 0.5;
const qreal kGapRatio = 0.22;

qreal cellRatio(QChar c)
{
    if (c.isDigit()) {
        return 1.0;
    }
    if (c == QLatin1Char('-')) {
        return 0.8;
    }
    if (c == QLatin1Char(':') || c == QLatin1Char('.')) {
        return 0.36;
    }
    return 0.6;
}

// 七段的亮灭：a 上、b 右上、c 右下、d 下、e 左下、f 左上、g 中。
unsigned segmentsOf(QChar c)
{
    static const unsigned kDigits[] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    if (c.isDigit()) {
        return kDigits[c.digitValue()];
    }
    if (c == QLatin1Char('-')) {
        return 0x40;
    }
    return 0;
}

QPolygonF horizontalSegment(qreal left, qreal right, qreal y, qreal t)
{
    QPolygonF poly;
    poly << QPointF(left, y) << QPointF(left + t / 2.0, y - t / 2.0)
         << QPointF(right - t / 2.0, y - t / 2.0) << QPointF(right, y)
         << QPointF(right - t / 2.0, y + t / 2.0) << QPointF(left + t / 2.0, y + t / 2.0);
    return poly;
}

QPolygonF verticalSegment(qreal x, qreal top, qreal bottom, qreal t)
{
    QPolygonF poly;
    poly << QPointF(x, top) << QPointF(x + t / 2.0, top + t / 2.0)
         << QPointF(x + t / 2.0, bottom - t / 2.0) << QPointF(x, bottom)
         << QPointF(x - t / 2.0, bottom - t / 2.0) << QPointF(x - t / 2.0, top + t / 2.0);
    return poly;
}

void drawDigit(QPainter *painter, const QRectF &cell, unsigned lit, const QColor &on,
               const QColor &off)
{
    const qreal t = cell.width() * 0.2;
    const qreal gap = t * 0.18;
    const qreal left = cell.left() + t / 2.0;
    const qreal right = cell.right() - t / 2.0;
    const qreal top = cell.top() + t / 2.0;
    const qreal middle = cell.center().y();
    const qreal bottom = cell.bottom() - t / 2.0;
    const QPolygonF segments[7] = {
        horizontalSegment(left + gap, right - gap, top, t),
        verticalSegment(right, top + gap, middle - gap, t),
        verticalSegment(right, middle + gap, bottom - gap, t),
        horizontalSegment(left + gap, right - gap, bottom, t),
        verticalSegment(left, middle + gap, bottom - gap, t),
        verticalSegment(left, top + gap, middle - gap, t),
        horizontalSegment(left + gap, right - gap, middle, t)};
    for (int i = 0; i < 7; ++i) {
        painter->setBrush((lit & (1u << i)) != 0 ? on : off);
        painter->drawPolygon(segments[i]);
    }
}

void drawDots(QPainter *painter, const QRectF &cell, bool colon, const QColor &on)
{
    const qreal side = cell.width() * 0.56;
    const qreal x = cell.center().x() - side / 2.0;
    painter->setBrush(on);
    if (colon) {
        painter->drawRect(QRectF(x, cell.top() + cell.height() * 0.28 - side / 2.0, side, side));
        painter->drawRect(QRectF(x, cell.top() + cell.height() * 0.72 - side / 2.0, side, side));
    } else {
        painter->drawRect(QRectF(x, cell.bottom() - side, side, side));
    }
}

}  // namespace

void drawSevenSegment(QPainter *painter, const QRectF &rect, const QString &text, const QColor &on,
                      const QColor &off)
{
    if (painter == nullptr || text.isEmpty() || rect.width() < 2.0 || rect.height() < 2.0) {
        return;
    }
    // 先按高度算总宽，放不下再按宽度缩高度。
    qreal units = 0.0;
    for (int i = 0; i < text.size(); ++i) {
        units += cellRatio(text.at(i));
    }
    units += kGapRatio * (text.size() - 1);
    qreal height = rect.height();
    qreal digit = height * kDigitAspect;
    if (digit * units > rect.width()) {
        digit = rect.width() / units;
        height = digit / kDigitAspect;
    }
    const qreal gap = digit * kGapRatio;
    qreal x = rect.center().x() - digit * units / 2.0;
    const qreal y = rect.center().y() - height / 2.0;
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(Qt::NoPen);
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        const QRectF cell(x, y, digit * cellRatio(c), height);
        if (c.isDigit()) {
            const QRectF digitCell(x, y, digit, height);
            drawDigit(painter, digitCell, segmentsOf(c), on, off);
        } else if (c == QLatin1Char('-')) {
            // 连字符只画中间一横，不在窄格里铺整组 7 段暗底，避免压到左右数字。
            const qreal t = digit * 0.2;
            const qreal inset = cell.width() * 0.14;
            painter->setBrush(on);
            painter->drawPolygon(
                horizontalSegment(cell.left() + inset, cell.right() - inset, cell.center().y(), t));
        } else if (c == QLatin1Char(':') || c == QLatin1Char('.')) {
            drawDots(painter, cell, c == QLatin1Char(':'), on);
        }
        x += cell.width() + gap;
    }
    painter->restore();
}

}  // namespace detail
}  // namespace symbols
}  // namespace arp
