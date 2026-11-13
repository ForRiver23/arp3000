#ifndef ARP_SYMBOLS_SYMBOL_TEXT_H
#define ARP_SYMBOLS_SYMBOL_TEXT_H

#include <QColor>
#include <QRectF>
#include <QString>

class QFont;
class QPainter;

namespace arp {
namespace symbols {
namespace detail {

// 名称标注：在 rect 里尽量放大，放不下则缩小，再放不下则按字换行。只给名称和标注用，不用于图形本身。
void drawFittedText(QPainter *painter, const QRectF &rect, const QString &text, const QColor &color);
// drawFittedText 用 base 字体画出的文字实际占的矩形，命中和重画范围用。
QRectF fittedTextBounds(const QFont &base, const QRectF &rect, const QString &text);

// 标注小字：在 rect 中央居中，按高度取字号。目录型标注图元的按钮文字用它。
void drawCenterLabel(QPainter *painter, const QRectF &rect, const QString &text, const QColor &color);

} // namespace detail
} // namespace symbols
} // namespace arp

#endif
