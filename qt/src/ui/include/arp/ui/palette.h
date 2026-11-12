#ifndef ARP_UI_PALETTE_H
#define ARP_UI_PALETTE_H

#include <QColor>
#include <QPalette>

class QApplication;

namespace arp {
namespace ui {

/* 深色监控风的共享调色板。Fusion + QPalette 覆盖全部角色和 Active / Inactive / Disabled 三组，
 * 替代各模块原来的 QSS。颜色只在这里定义，界面文件不写色值。 */
class Palette {
public:
    static QPalette monitorPalette();
    static void apply(QApplication *app);

    static QColor window();
    static QColor base();
    static QColor text();
    static QColor button();
    static QColor highlight();
    static QColor muted();
    static QColor accent();
    // 比窗口底色略亮的一层：任务栏、页头、工具条、信息条的底色。
    static QColor panel();
    // 分隔线和面板描边。
    static QColor border();
    // 当前项指示（选中页签下划线、打开窗口的标记、焦点条）。
    static QColor accentBright();
};

} // namespace ui
} // namespace arp

#endif
