#ifndef ARP_UI_METRICS_H
#define ARP_UI_METRICS_H

#include <QString>

class QApplication;
class QFontMetrics;

namespace arp {
namespace ui {

/* 字体、字号、间距和行高的唯一来源。各模块不再自己定字号。 */
class Metrics {
public:
    static QString fontFamily();
    static int bodyPointSize();
    static int gap();
    static int rowHeight(const QFontMetrics &metrics);
    static void applyFont(QApplication *app);

    /* 高 DPI：按系统缩放原样缩放（125% 就是 1.25 倍，150% 就是 1.5 倍），字和控件一起放大。
     * 必须在建 QApplication 之前调用；各界面程序的 main 都用它，不再各自设属性。 */
    static void prepareHighDpi();
};

} // namespace ui
} // namespace arp

#endif
