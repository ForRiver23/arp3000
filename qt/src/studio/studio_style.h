#ifndef ARP_STUDIO_STYLE_H
#define ARP_STUDIO_STYLE_H

#include <QColor>
#include <QString>

class QApplication;
class QLayout;
class QTableView;
class QWidget;
namespace arp {
namespace studio {


enum class StudioTone {
    None = 0,
    Normal = 1,
    Alarm = 2,
    Maintenance = 3
};

/* Shared QSS and layout for the shell and for arp_proto_page, arp_commcfg, arp_dbcfg.
 * Apply once on QApplication. Pages call polish() on each QLayout, prepareView() on
 * each QTableView, and applyTone() for normal / alarm / maintenance.
 * Do not call setStyleSheet on a page, and do not set a fixed width on text.
 * Font, point size, spacing, and the three status colors are defined only here.
 * The font is one that can draw Chinese.
 */
class StudioStyle {
public:
    static int pointSize();
    static QString fontFamily();
    static int gap();
    static int fieldWidth();
    static int textWidth(const QString& text);

    static QColor background(StudioTone tone);
    static QColor foreground(StudioTone tone);
    static QString toneKey(StudioTone tone);

    static bool fusionApplied();
    static void apply(QApplication* app);
    static void polish(QLayout* layout);
    static void prepareView(QTableView* view);
    static void applyTone(QWidget* widget, StudioTone tone);
    static QString styleSheet();
};


}  // namespace studio
}  // namespace arp

#endif
