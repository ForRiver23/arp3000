#ifndef ARP_UI_PALETTE_H
#define ARP_UI_PALETTE_H

#include "arp/ui/export.h"

#include <QColor>
#include <QPalette>

class QApplication;

namespace arp {
namespace ui {

/* 共享调色板。Fusion + QPalette 覆盖全部角色和 Active / Inactive / Disabled 三组，替代各模块原来的 QSS。
 * 程序统一用纸面调色板（applyPaper）；深色一组（monitorPalette）留给深色底的场合。
 * 颜色只在这里定义，界面文件不写色值。 */
class ARP_UI_EXPORT Palette {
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

    /* 白底黑字的纸面调色板：组态工具和运行程序的全部窗口（任务栏、登录、告警窗、实时数据、报表、
     * 报文监视）都用它。画面画布另用黑底，不随它。 */
    static QPalette paperPalette();
    static void applyPaper(QApplication *app);
    static QColor paperHighlight();
    /* NS3000（Qt 4 经典）的选中色：钢蓝底、白字。 */
    static QColor classicSelection();
    /* 组态工具照 NS3000 用钢蓝选中色（表格行、单格、导航树、文字选中），窗口失去焦点时也不变灰。
     * 在 applyPaper 之后调。 */
    static void applyClassicSelection(QApplication *app);
    static QColor paperMuted();
    /* 纸面上「完成、通过」一类的结论字（深绿，白底上够亮也不刺眼）：操作票的已完成、预演通过。 */
    static QColor paperSuccess();

    /* 浅底（纸面）还是深底。状态色、按钮角色、文字角色和图标按它取对应的一组颜色。 */
    static bool isPaper(const QPalette &palette);

    /* 界面图标、线条记号的墨色 #303030（单色细线图标，README「图标」）。组态工具里自己画的小图标
     * （格式工具栏的颜色、线型样例）也用它。 */
    static QColor iconInk();
    /* 按调色板明暗取图标墨色：纸面（浅底）是 iconInk()；深色底上改用亮色（同深色一组的字色），
     * 免得黑底上画黑标看不见。 */
    static QColor iconInkFor(const QPalette &palette);

    /* 运行任务栏的时钟：NS3000 任务栏的黑底亮绿字。 */
    static QColor clockFace();
    static QColor clockInk();
};

} // namespace ui
} // namespace arp

#endif
