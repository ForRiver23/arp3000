#include "realtime_style.h"

#include <QApplication>
#include <QFont>

namespace arp {

QColor realtimeNormalBackground()
{
    return QColor(226, 243, 230);
}

QColor realtimeAlarmBackground()
{
    return QColor(253, 226, 226);
}

QColor realtimeNormalForeground()
{
    return QColor(27, 94, 32);
}

QColor realtimeAlarmForeground()
{
    return QColor(155, 28, 28);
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
        "  padding: 6px 8px;"
        "  border: 0px;"
        "  border-right: 1px solid #d5dbe3;"
        "  border-bottom: 1px solid #c5ced8;"
        "  background: #eef2f6;"
        "}"
        "QTabWidget::pane { border: 1px solid #c5ced8; }"
        "QTabBar::tab { padding: 6px 14px; }"
        "QPushButton { padding: 4px 12px; }"
        "QLineEdit { padding: 4px 6px; }"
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
