#ifndef ARP_UI_METRICS_H
#define ARP_UI_METRICS_H

#include <QFont>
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
    // 辅助说明（日期、角色、计数）的字号。
    static int smallPointSize();
    // 页头和对话框标题、任务栏时钟的字号。
    static int titlePointSize();
    static int gap();
    static int rowHeight(const QFontMetrics &metrics);
    static void applyFont(QApplication *app);
    // 以程序字体为底，改字号和粗细。
    static QFont font(int pointSize, bool bold = false);
};

} // namespace ui
} // namespace arp

#endif
