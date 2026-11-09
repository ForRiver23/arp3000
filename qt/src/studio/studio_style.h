#ifndef ARP_STUDIO_STYLE_H
#define ARP_STUDIO_STYLE_H

#include <QColor>
#include <QString>

class QApplication;
class QLayout;
class QTableView;
class QWidget;

enum class StudioTone {
    None = 0,
    Normal = 1,
    Alarm = 2,
    Maintenance = 3
};

/* 字体、字号、间距、正常/告警/检修颜色只在这里定义。 */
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

#endif
