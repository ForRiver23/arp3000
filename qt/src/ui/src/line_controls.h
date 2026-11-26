#ifndef ARP_UI_LINE_CONTROLS_H
#define ARP_UI_LINE_CONTROLS_H

#include <QRect>
#include <QSize>
#include <QStyle>

class QPainter;
class QStyleOption;
class QStyleOptionButton;
class QStyleOptionDockWidget;
class QStyleOptionHeader;
class QStyleOptionMenuItem;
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

/* 分组框：标题位置照旧；浅色纸面下画成淡圆角白底卡片加浅灰细边，深色底与扁平框只画单像素细线。 */
void drawGroupFrame(const QStyle *style, const QStyleOption *option, QPainter *painter,
                    const QWidget *widget);
/* 提示框：提示底色（纸面上是白）加一圈柔和细线，同菜单。 */
void drawTipPanel(const QStyleOption *option, QPainter *painter);
/* 分隔条：平时不画（只是一道空隙），悬停、拖动时铺一层浅的选中色；不画 Fusion 的点阵。原先正中
 * 画一道短线当把手，实际屏幕上像一道残留的划痕（用户 2026-11-26 截图），去掉。 */
void drawSplitterHandle(const QStyleOption *option, QPainter *painter);

/* 单行输入框、下拉框、数字框外框：平底微圆角细线框，悬停略深，获焦铺钴蓝细环。 */
void drawLineEditPanel(const QStyleOption *option, QPainter *painter);
/* 普通按钮与主操作按钮：去 3D 渐变，平底轻抬升；主操作与缺省按钮带钴蓝强调细边。 */
void drawPushButtonBevel(const QStyleOptionButton *btn, QPainter *painter, const QWidget *widget);
/* 工具按钮：平底微圆角悬停与按下状态，保留状态色与非自动抬起按钮的边界。 */
void drawToolButtonPanel(const QStyleOption *option, QPainter *painter, const QWidget *widget);
/* 表头：平底冷石板浅灰、底部细分隔线与柔和列分隔线，取代 Fusion 的 3D 渐变表头。 */
void drawHeaderSection(const QStyleOptionHeader *header, QPainter *painter);
/* 表格左上角方块（QTableCornerButton）：平底冷石板浅灰与表头无缝对齐。 */
void drawTableCorner(const QStyleOption *option, QPainter *painter);
/* 表格/树/列表与面板外框：单像素柔和细线。 */
void drawFramePanel(const QStyleOption *option, QPainter *painter);
/* 弹出菜单外框与分隔线。 */
void drawMenuPanel(const QStyleOption *option, QPainter *painter);
void drawMenuSeparator(const QStyleOptionMenuItem *item, QPainter *painter);
/* 菜单栏底条与条目。 */
void drawMenuBarPanel(const QStyleOption *option, QPainter *painter);
void drawMenuBarItem(const QStyle *style, const QStyleOptionMenuItem *item, QPainter *painter);
/* 工具栏底条与分隔细线：仅顶层主窗工具栏画底部分隔线，嵌入布局的局部工具条不留断线。 */
void drawToolBarPanel(const QStyleOption *option, QPainter *painter, const QWidget *widget);
void drawToolBarSeparator(const QStyleOption *option, QPainter *painter);
/* 停靠窗标题条：清晰冷灰底带、底部细分隔线与加粗标题。 */
void drawDockTitle(const QStyle *style, const QStyleOptionDockWidget *dock, QPainter *painter,
                   const QWidget *widget);

}  // namespace ui
}  // namespace arp

#endif
