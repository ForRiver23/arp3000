#include "realtime_style.h"

#include <QApplication>
#include <QFont>

namespace arp {

QColor realtimeAlarmBackground()
{
    return QColor(253, 226, 226);
}

QColor realtimeAlarmForeground()
{
    return QColor(155, 28, 28);
}

QColor realtimeLowAlarmBackground()
{
    return QColor(255, 236, 204);
}

QColor realtimeLowAlarmForeground()
{
    return QColor(122, 78, 0);
}

QString realtimeStyleSheet()
{
    return QStringLiteral(
        "QWidget { font-size: 10pt; }"
        "QTableView {"
        "  gridline-color: #d5dbe3;"
        "  selection-background-color: #cfe3f7;"
        "  selection-color: #102030;"
        "  alternate-background-color: #f6f8fb;"
        "}"
        "QHeaderView::section {"
        "  padding: 4px 6px;"
        "  border: 0px;"
        "  border-right: 1px solid #d5dbe3;"
        "  border-bottom: 1px solid #c5ced8;"
        "  background: #eef2f6;"
        "  color: #243140;"
        "}"
        "QTabWidget::pane { border: 1px solid #c5ced8; top: -1px; background: #ffffff; }"
        "QTabBar::tab {"
        "  background: #e7edf3;"
        "  color: #243140;"
        "  border: 1px solid #c5ced8;"
        "  padding: 4px 12px;"
        "  margin-right: 4px;"
        "  min-width: 48px;"
        "}"
        "QTabBar::tab:!selected {"
        "  background: #e7edf3;"
        "  color: #243140;"
        "  margin-top: 2px;"
        "}"
        "QTabBar::tab:selected {"
        "  background: #ffffff;"
        "  color: #102030;"
        "  border: 1px solid #1f4e79;"
        "  border-bottom: 2px solid #1f4e79;"
        "  font-weight: 600;"
        "}"
        "QPushButton { padding: 4px 8px; background: #ffffff; color: #243140; border: 1px solid #c5ced8; }"
        "QPushButton#selectButton {"
        "  background: #ffffff;"
        "  color: #1f4e79;"
        "  border: 1px solid #1f4e79;"
        "  font-weight: 600;"
        "}"
        "QPushButton#executeButton {"
        "  background: #1f4e79;"
        "  color: #ffffff;"
        "  border: 1px solid #163a5c;"
        "  font-weight: 700;"
        "}"
        "QPushButton#cancelButton {"
        "  background: #fffdf8;"
        "  color: #6b4a12;"
        "  border: 1px dashed #8a5a00;"
        "  font-weight: 600;"
        "}"
        "QLineEdit, QComboBox { padding: 4px 6px; }"
        "QScrollArea#realtimeRailLeft, QScrollArea#realtimeRailRight {"
        "  border: 0px;"
        "  background: #f7f9fb;"
        "}"
        "QSplitter::handle { background: #d5dbe3; }");
}

void applyRealtimeChrome(QApplication *application)
{
    application->setStyle(QStringLiteral("Fusion"));
    QFont font(QStringLiteral("WenQuanYi Micro Hei"));
    font.setPointSize(10);
    font.setStyleHint(QFont::SansSerif);
    application->setFont(font);
    application->setStyleSheet(realtimeStyleSheet());
}

} // namespace arp
