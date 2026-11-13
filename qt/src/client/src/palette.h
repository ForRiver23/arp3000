#ifndef ARP_CLIENT_PALETTE_H
#define ARP_CLIENT_PALETTE_H

#include <QColor>
#include <QString>

class QApplication;
class QWidget;

namespace arp {
namespace client {

/* 零 QSS：只用 Fusion、QPalette、字体和边距。颜色、字号、间距都转接 arp_ui 的共享定义，界面文件不写色值。 */
class Palette {
public:
    static QColor paper();
    static QColor surface();
    static QColor altRow();
    static QColor ink();
    static QColor alarmBg();
    static QColor alarmFg();
    static QColor lowBg();
    static QColor lowFg();
    static QColor maintBg();
    static QColor maintFg();
    static int gap();

    static QString fontFamily();
    static void apply(QApplication *app);
    static void applyBar(QWidget *widget);
    static void applyClock(QWidget *widget);
    static void tone(QWidget *widget, const QColor &bg, const QColor &fg, bool on);
};

} // namespace client
} // namespace arp

#endif
