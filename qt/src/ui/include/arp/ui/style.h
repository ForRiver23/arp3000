#ifndef ARP_UI_STYLE_H
#define ARP_UI_STYLE_H

#include "arp/ui/export.h"

#include <QIcon>
#include <QProxyStyle>

namespace arp {
namespace ui {

/*
 * 各界面程序共用的控件画法：以 Fusion 为底，只改 Fusion 画得不合版式的地方，不用样式表。
 *   - 分区标题（QToolBox 的页签，如组态工具的配置导航）：Fusion 画成带斜角的老式页签，
 *     这里画成整行平底标题，左边是展开方框（当前分区「−」、其余「+」，同树的展开指示），当前分区加粗，
 *     底边一条分隔线；标题之间不再留布局间距，只隔这一条线。
 *   - 下拉框：外框和单行输入框一样（同高、同底色、同边框和焦点色），右边一道细线折角当箭头，
 *     不画 Fusion 带渐变的按钮；悬停铺一层浅的选中色（用户 2026-11-24「重新设计下拉框」）。
 *     弹出成下拉列表，最多 maxVisibleItems 行（缺省 10），多的滚动（用户 2026-11-19
 *     「字体选择下拉框过高」）；Fusion 原来弹成菜单，条目多时铺满整屏。
 *   - 经典样子（setClassicLook 打开，组态工具用；用户 2026-11-25
 *     「参照 NS3000 的样子」）：上、下两种方向的页签画成 NS3000（Qt 4 经典）
 *     那样的灰底凸起页签，外圈轮廓、左上亮边、右边两道暗边，选中的高出一截、
 *     底色浅一档、和页面连成一片；页签矮而紧，字不加粗；关闭按钮是一道细线叉，
 *     悬停时凸起一个小方框。选中色深（导航树的钢蓝）的树，悬停只铺一层很浅的选中色。
 *     表格（用户 2026-11-25「优化表格列宽显示，与选中效果（行与单格）」）：格子里的字左右各留一个
 *     间距、不贴格线，列宽按内容量时连这段一起算；表头字两边也各多一个间距；格线深一档；
 *     选中的行、格铺钢蓝白字，当前格（有焦点时）照 NS3000 是白底、一圈深色细框，
 *     整行选中时也看得出光标在哪一格。
 *   - Qt 自带控件按界面图标的细线风格画（用户 2026-11-26「深入的检查一次ui与图标避免割裂
 *     图标统一风格重新设计」，src/line_controls.h）：箭头一律是下拉框那种细线折角（数字框、
 *     工具按钮下拉、子菜单、表头排序、滚动条、页签条滚动）；复选框、单选钮、格内勾选是一个
 *     像素的方框、圆圈加细线勾、圆点，菜单里只画勾；数字框同单行输入框高；滚动条、进度条、
 *     分组框、提示框、分隔条是平的，不画渐变和圆角浅框。标准图标（消息框、日历翻页、搜索框
 *     清除、工具栏溢出、停靠窗按钮）换成同风格的单色细线图（src/line_icon_engine.h）。
 * Palette::apply / applyPaper 设置它。
 */
class ARP_UI_EXPORT Style : public QProxyStyle {
public:
    Style();

    /* 程序里的页签和导航树画成经典样子（见上）。程序启动时设一次。 */
    void setClassicLook(bool on) { m_classicLook = on; }
    bool classicLook() const { return m_classicLook; }

    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override;
    /* 树形菜单（docs/ui/studio-frame.md 图标与树形菜单）：有子节点的画方框加减号（收起「+」、
     * 展开「−」），层级之间画点线；树的行悬停时铺一层浅的选中色。 */
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    /* 标准图标（停靠窗按钮、消息框、日历翻页、搜索框清除、工具栏溢出）用细线图（同界面图标）。 */
    QIcon standardIcon(StandardPixmap standardIcon, const QStyleOption *option = nullptr,
                       const QWidget *widget = nullptr) const override;
    /* 下拉框弹出成下拉列表：最多显示 maxVisibleItems 行，多的在列表里滚动。 */
    int styleHint(StyleHint hint, const QStyleOption *option = nullptr,
                  const QWidget *widget = nullptr,
                  QStyleHintReturn *returnData = nullptr) const override;
    /* 下拉框、数字框、滚动条的外框、箭头和大小。 */
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex *option,
                            QPainter *painter, const QWidget *widget = nullptr) const override;
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex *option,
                         SubControl subControl, const QWidget *widget = nullptr) const override;
    QSize sizeFromContents(ContentsType type, const QStyleOption *option, const QSize &size,
                           const QWidget *widget = nullptr) const override;
    /* 配置导航的分区标题之间不留布局间距；消息框图标 32。 */
    int pixelMetric(PixelMetric metric, const QStyleOption *option = nullptr,
                    const QWidget *widget = nullptr) const override;

private:
    bool m_classicLook;
};

} // namespace ui
} // namespace arp

#endif
