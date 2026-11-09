#ifndef ARP_REALTIME_STYLE_H
#define ARP_REALTIME_STYLE_H

#include <QColor>
#include <QString>

class QApplication;

namespace arp {

QColor realtimeNormalBackground();
QColor realtimeAlarmBackground();
QColor realtimeNormalForeground();
QColor realtimeAlarmForeground();
QString realtimeStyleSheet();
void applyRealtimeChrome(QApplication *application);

} // namespace arp

#endif
