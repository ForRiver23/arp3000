#ifndef ARP_UI_LINE_CONTROLS_H
#define ARP_UI_LINE_CONTROLS_H

#include <QRect>
#include <QSize>
#include <QStyle>

class QPainter;
class QStyleOption;
class QStyleOptionProgressBar;
class QStyleOptionSlider;
class QStyleOptionSpinBox;
class QWidget;

namespace arp {
namespace ui {

/*
 * Qt 自带控件按界面图标的细线风格重画（用户 2026-11-26「深入的检查一次ui与图标避免割裂 图标统一风格
 * 重新设计」）。原来是 Fusion 的样子：实心小三角、渐变按钮、粗勾、圆角浅框，和下拉框、树、页签放在
 * 一起看着割裂。这里只换画法，控件大小、位置照旧（数字框改成和单行输入框、下拉框一样高）。
 * 颜色都取调色板，深色、浅色底都能用。
 */

/* 复选框（表格格内的勾选、分组框的勾选同用）：一个像素的方框，勾是细线勾，部分选中是一道横线
 * （同树的「−」）。菜单里只画勾、不画框（同 Windows 和 NS3000 的菜单）。 */
void drawCheckIndicator(const QStyleOption *option, QPainter *painter, const QWidget *widget);
/* 单选钮：一个像素的圆圈，选中时中间一个实心圆点。 */
void drawRadioIndicator(const QStyleOption *option, QPainter *painter);
/* 工具按钮的下拉箭头、子菜单箭头、页签条的滚动按钮：细线折角，大小同下拉框的箭头
 * （格子小时缩小）。 */
void drawArrowIndicator(QStyle::PrimitiveElement element, const QStyleOption *option,
                        QPainter *painter, const QWidget *widget);
/* 表头的排序箭头：细线折角，升序朝上、降序朝下（同原来的 Fusion）。 */
void drawHeaderArrow(const QStyleOption *option, QPainter *painter);

/* 数字框（QSpinBox、QDoubleSpinBox、不带日历的日期时间框）：外框同单行输入框，右边一格上下两个
 * 细线折角，格宽同下拉框的箭头格；悬停、按下铺一层浅的选中色（同下拉框）。 */
void drawSpinBox(const QStyle *style, const QStyleOptionSpinBox *box, QPainter *painter,
                 const QWidget *widget);
QRect spinBoxRect(const QStyle *style, const QStyleOptionSpinBox *box,
                  QStyle::SubControl subControl, const QWidget *widget);
/* 高度同单行输入框；宽度是内容加两边边框、里面输入框的左右边距和箭头一格。 */
QSize spinBoxSize(const QStyle *style, const QStyleOptionSpinBox *box, const QSize &contents,
                  const QWidget *widget);

/* 滚动条：平底（窗口底色），滑块是一条灰色平块，悬停、拖动时加深；两头的按钮是细线折角，
 * 到头的一边变灰。不画 Fusion 的渐变和边框。 */
void drawScrollBar(const QStyle *style, const QStyleOptionSlider *bar, QPainter *painter,
                   const QWidget *widget);

/* 进度条：白底一圈中灰细线，进度是选中色平块；不画渐变和斜纹。忙碌（最小、最大都为 0）时
 * 返回 false，照旧用 Fusion 的动画。 */
void drawProgressGroove(const QStyleOption *option, QPainter *painter);
bool drawProgressContents(const QStyleOptionProgressBar *bar, QPainter *painter);

/* 分组框：标题位置照旧，框是一圈一个像素的中灰细线（扁平的只画上边），不画 Fusion 的圆角浅框。 */
void drawGroupFrame(const QStyle *style, const QStyleOption *option, QPainter *painter,
                    const QWidget *widget);
/* 提示框：提示底色（纸面上是白）加一圈深灰细线，同菜单。 */
void drawTipPanel(const QStyleOption *option, QPainter *painter);
/* 分隔条：平时不画（只是一道空隙），悬停、拖动时铺一层浅的选中色；不画 Fusion 的点阵。原先正中
 * 画一道短线当把手，实际屏幕上像一道残留的划痕（用户 2026-11-26 截图），去掉。 */
void drawSplitterHandle(const QStyleOption *option, QPainter *painter);

}  // namespace ui
}  // namespace arp

#endif
