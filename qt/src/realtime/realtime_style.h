#ifndef ARP_REALTIME_STYLE_H
#define ARP_REALTIME_STYLE_H

#include <QColor>

class QApplication;
class QPushButton;
class QTableView;
class QWidget;

namespace arp {

/* 零 QSS：实时页只用 Fusion、QPalette、字体和边距，不调用 setStyleSheet。 */

QColor realtimeAlarmBackground();
QColor realtimeAlarmForeground();
QColor realtimeLowAlarmBackground();
QColor realtimeLowAlarmForeground();

enum class RealtimeButtonRole {
    Select,
    Execute,
    Cancel
};

void applyRealtimeChrome(QApplication *application);
void applyRealtimePaper(QWidget *root);
void styleRealtimeTable(QTableView *view);
void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role);

} // namespace arp

#endif
