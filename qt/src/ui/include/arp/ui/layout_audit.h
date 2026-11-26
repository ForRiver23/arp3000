#ifndef ARP_UI_LAYOUT_AUDIT_H
#define ARP_UI_LAYOUT_AUDIT_H

#include "arp/ui/export.h"

#include <QCoreApplication>
#include <QSize>
#include <QStringList>

class QWidget;

namespace arp {
namespace ui {

/*
 * 版面检查：在给定屏幕尺寸和缩放下，找出文字放不下的控件。只看已显示的控件，按各自的字体量：
 *   - 标签、按钮、复选框、导航页签按钮的宽高小于文字（加图标）需要的尺寸；
 *   - 下拉框编辑区放不下任一选项，日期和数值框、只读输入框放不下当前内容；
 *   - 页签和表头的文字被截短，表格行高小于字高，表格里看得见的格子被截成「…」（悬停能看全文的不算）；
 *   - 工具条放不下，按钮被收进溢出菜单；
 *   - 顶层窗口超出屏幕。
 * 每条问题一行中文，空表示通过。各程序的 --layout-check 用它在 1920x1080、2560x1440 各缩放下检查。
 */
class ARP_UI_EXPORT LayoutAudit {
    Q_DECLARE_TR_FUNCTIONS(arp::ui::LayoutAudit)

public:
    static QStringList findProblems(QWidget *window, const QSize &screen);
};

} // namespace ui
} // namespace arp

#endif
