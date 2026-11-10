#ifndef ARP_REALTIME_STYLE_H
#define ARP_REALTIME_STYLE_H

#include <QColor>

class QApplication;
class QPushButton;
class QTableView;

namespace arp {

/* 零 QSS：实时页只用 Fusion、QPalette、字体和边距，不调用 setStyleSheet。 */

QColor realtimeAlarmBackground();
QColor realtimeAlarmForeground();
QColor realtimeLowAlarmBackground();
QColor realtimeLowAlarmForeground();

enum RealtimeButtonRole {
    RealtimeSelectButton,
    RealtimeExecuteButton,
    RealtimeCancelButton
};

void applyRealtimeChrome(QApplication *application);
void styleRealtimeTable(QTableView *view);
void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role);

} // namespace arp

#endif
