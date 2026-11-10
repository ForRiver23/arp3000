#include "realtime_style.h"

#include <QApplication>
#include <QFont>
#include <QHeaderView>
#include <QPalette>
#include <QPushButton>
#include <QTableView>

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

void applyRealtimeChrome(QApplication *application)
{
    application->setStyle(QStringLiteral("Fusion"));
    QFont font(QStringLiteral("WenQuanYi Micro Hei"));
    font.setPointSize(10);
    font.setStyleHint(QFont::SansSerif);
    application->setFont(font);
}

void styleRealtimeTable(QTableView *view)
{
    if (view == 0) {
        return;
    }
    QPalette body = view->palette();
    body.setColor(QPalette::Base, QColor(255, 255, 255));
    body.setColor(QPalette::AlternateBase, QColor(246, 248, 251));
    body.setColor(QPalette::Text, QColor(16, 32, 48));
    body.setColor(QPalette::Highlight, QColor(207, 227, 247));
    body.setColor(QPalette::HighlightedText, QColor(16, 32, 48));
    view->setPalette(body);

    QPalette header = view->horizontalHeader()->palette();
    header.setColor(QPalette::Button, QColor(238, 242, 246));
    header.setColor(QPalette::Window, QColor(238, 242, 246));
    header.setColor(QPalette::ButtonText, QColor(36, 49, 64));
    header.setColor(QPalette::WindowText, QColor(36, 49, 64));
    view->horizontalHeader()->setPalette(header);
}

void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role)
{
    if (button == 0) {
        return;
    }
    QPalette palette = button->palette();
    QFont font = button->font();
    switch (role) {
    case RealtimeButtonRole::Select:
        palette.setColor(QPalette::ButtonText, QColor(31, 78, 121));
        font.setBold(true);
        break;
    case RealtimeButtonRole::Execute:
        palette.setColor(QPalette::Button, QColor(31, 78, 121));
        palette.setColor(QPalette::ButtonText, QColor(255, 255, 255));
        font.setBold(true);
        break;
    case RealtimeButtonRole::Cancel:
        palette.setColor(QPalette::Button, QColor(255, 253, 248));
        palette.setColor(QPalette::ButtonText, QColor(107, 74, 18));
        break;
    }
    button->setPalette(palette);
    button->setFont(font);
}

} // namespace arp
