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
};

} // namespace ui
} // namespace arp

#endif
