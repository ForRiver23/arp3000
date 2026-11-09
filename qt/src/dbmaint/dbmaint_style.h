#ifndef ARP_DBMAINT_STYLE_H
#define ARP_DBMAINT_STYLE_H

#include <QColor>
#include <QString>

class QApplication;
class QLayout;
class QTableView;
class QWidget;

namespace arp {
namespace dbmaint {

enum Tone {
    ToneNone = 0,
    ToneNormal = 1,
    ToneAlarm = 2,
    ToneMaintenance = 3
};

class DbMaintStyle {
public:
    static int pointSize();
    static QString fontFamily();
    static int gap();
    static int textWidth(const QString &text);
    static QColor background(Tone tone);
    static QColor foreground(Tone tone);
    static QString toneKey(Tone tone);
    static QString styleSheet();
    static void apply(QApplication *app);
    static void polish(QLayout *layout);
    static void prepareView(QTableView *view);
    static void applyTone(QWidget *widget, Tone tone);
};

} // namespace dbmaint
} // namespace arp

#endif
