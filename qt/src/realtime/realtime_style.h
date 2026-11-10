#ifndef ARP_REALTIME_STYLE_H
#define ARP_REALTIME_STYLE_H

#include <QColor>
#include <QString>

class QApplication;

namespace arp {

QColor realtimeAlarmBackground();
QColor realtimeAlarmForeground();
QColor realtimeLowAlarmBackground();
QColor realtimeLowAlarmForeground();
QString realtimeStyleSheet();
void applyRealtimeChrome(QApplication *application);

} // namespace arp

#endif
