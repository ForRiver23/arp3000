#ifndef ARP_CANVAS_COLOR_SWATCH_H
#define ARP_CANVAS_COLOR_SWATCH_H

#include <QColor>
#include <QPixmap>
#include <QString>

class QFontMetrics;
class QToolButton;

namespace arp {
namespace canvas {

/* 色样：两个字高宽、一个字高高，随字号缩放；无效颜色画一道斜线。 */
QPixmap colorSwatch(const QFontMetrics &metrics, const QColor &color);

/* 颜色按钮：图标是一块色样（无效颜色画一道斜线），文字是颜色值，没设颜色时写 none。
 * 图元属性窗和文字属性窗共用。 */
void paintSwatch(QToolButton *button, const QColor &color, const QString &none);

}  // namespace canvas
}  // namespace arp

#endif
