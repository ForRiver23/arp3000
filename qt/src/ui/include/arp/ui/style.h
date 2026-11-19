#ifndef ARP_UI_STYLE_H
#define ARP_UI_STYLE_H

#include <QProxyStyle>

namespace arp {
namespace ui {

/*
 * 各界面程序共用的控件画法：以 Fusion 为底，只改 Fusion 画得不合版式的地方，不用样式表。
 *   - 分区标题（QToolBox 的页签，如组态工具的配置导航）：Fusion 画成带斜角的老式页签，
 *     这里画成整行平底标题，左边是展开方框（当前分区「−」、其余「+」，同树的展开指示），当前分区加粗，
 *     底边一条分隔线。
 *   - 下拉框：Fusion 把不可编辑下拉框弹成菜单，所有条目一次摆开，条目多时（系统的几百个字体）铺满
 *     整屏；这里弹成下拉列表，最多 maxVisibleItems 行（缺省 10），多的滚动（用户 2026-11-19
 *     「字体选择下拉框过高」）。
 * Palette::apply / applyPaper 设置它。
 */
class Style : public QProxyStyle {
public:
    Style();

    void drawControl(ControlElement element, const QStyleOption *option, QPainter *painter,
                     const QWidget *widget = nullptr) const override;
    /* 树形菜单（docs/ui/studio-frame.md 图标与树形菜单）：有子节点的画方框加减号（收起「+」、
     * 展开「−」），层级之间画点线；树的行悬停时铺一层浅的选中色。 */
    void drawPrimitive(PrimitiveElement element, const QStyleOption *option, QPainter *painter,
                       const QWidget *widget = nullptr) const override;
    /* 下拉框弹出成下拉列表：最多显示 maxVisibleItems 行，多的在列表里滚动。 */
    int styleHint(StyleHint hint, const QStyleOption *option = nullptr,
                  const QWidget *widget = nullptr,
                  QStyleHintReturn *returnData = nullptr) const override;
};

} // namespace ui
} // namespace arp

#endif
