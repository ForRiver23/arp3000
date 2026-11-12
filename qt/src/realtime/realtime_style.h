#ifndef ARP_REALTIME_STYLE_H
#define ARP_REALTIME_STYLE_H

#include <QColor>

class QApplication;
class QPushButton;
class QTableView;

namespace arp {

/* 零 QSS：实时页只用 Fusion、共享深色 QPalette、字体和边距，不调用 setStyleSheet。
 * 告警、超下限、品质异常三种着色都转接 arp_ui 的状态色（docs/ui/runtime-shell.md 第 4 节）。 */

QColor realtimeAlarmBackground();
QColor realtimeAlarmForeground();
QColor realtimeLowAlarmBackground();
QColor realtimeLowAlarmForeground();
QColor realtimeInvalidBackground();
QColor realtimeInvalidForeground();

enum class RealtimeButtonRole {
    Select,
    Execute,
    Cancel
};

/* 演示程序单独运行时用：与 arp_client 相同的 Fusion、深色调色板和字体。 */
void applyRealtimeChrome(QApplication *application);
void styleRealtimeTable(QTableView *view);
void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role);

} // namespace arp

#endif
