#ifndef ARP_COMMCFG_STYLE_H
#define ARP_COMMCFG_STYLE_H

#include <QColor>
#include <QString>

class QApplication;
class QGroupBox;
class QLayout;
class QTableView;
class QWidget;

namespace arp {
namespace commcfg {

enum CommCfgTone {
    CommCfgToneNone = 0,
    CommCfgToneNormal = 1,
    CommCfgToneAlarm = 2,
    CommCfgToneMaintenance = 3
};

/* 与 qt/src/studio/studio_style 保持同一套 Fusion、字号与 QSS 约定。 */
class CommCfgStyle
{
public:
    static int pointSize();
    static QString fontFamily();
    static int gap();
    static int fieldWidth();

    static QColor background(CommCfgTone tone);
    static QColor foreground(CommCfgTone tone);
    static QString toneKey(CommCfgTone tone);

    static bool fusionApplied();
    static void apply(QApplication *app);
    static void polish(QLayout *layout);
    static void tightenGroup(QGroupBox *box);
    static void prepareDataGrid(QTableView *view);
    static void applyTone(QWidget *widget, CommCfgTone tone);
    static QString styleSheet();
};

} // namespace commcfg
} // namespace arp

#endif // ARP_COMMCFG_STYLE_H
