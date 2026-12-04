#ifndef ARP_UI_METRICS_H
#define ARP_UI_METRICS_H

#include "arp/ui/export.h"

#include <QString>

class QApplication;
class QFont;
class QFontMetrics;

namespace arp {
namespace ui {

/* 字体、字号、间距和行高的唯一来源。各模块不再自己定字号。 */
class ARP_UI_EXPORT Metrics {
public:
    static QString fontFamily();
    static int bodyPointSize();
    static int gap();
    static int rowHeight(const QFontMetrics &metrics);
    /* 树形菜单：行高是字高加 2，比表格行矮，一屏多看几行；展开方框边长随字高取奇数（9 到 15），
     * 层级缩进是方框的两倍加 1，连线落在方框正中（docs/ui/studio-frame.md 图标与树形菜单）。 */
    static int treeRowHeight(const QFontMetrics &metrics);
    static int treeBoxSide(const QFontMetrics &metrics);
    static int treeIndent(const QFontMetrics &metrics);
    static void applyFont(QApplication *app);
    /* 字的画法：灰度抗锯齿、按像素对齐。程序字体用它；画面、报表里按名字另起的字体
     * （QFont(family) 不带程序字体的这两项）也要用它，否则 Windows 按 ClearType 画，
     * 字边发蓝发橙。 */
    static void applyTextRendering(QFont *font);

    /* 高 DPI：按系统缩放原样缩放（125% 就是 1.25 倍，150% 就是 1.5 倍），字和控件一起放大；
     * 另外去掉对话框标题栏上没用的「?」。必须在建 QApplication 之前调用；各界面程序的 main 都用它，
     * 不再各自设属性。 */
    static void prepareHighDpi();
};

} // namespace ui
} // namespace arp

#endif
