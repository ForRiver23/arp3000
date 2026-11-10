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
};

} // namespace ui
} // namespace arp

#endif
