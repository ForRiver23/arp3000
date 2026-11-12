#include "realtime_style.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QApplication>
#include <QFont>
#include <QHeaderView>
#include <QPalette>
#include <QPushButton>
#include <QTableView>

namespace arp {

QColor realtimeAlarmBackground()
{
    return ui::StatusColors::background(ui::StatusTone::Alarm, true);
}

QColor realtimeAlarmForeground()
{
    return ui::StatusColors::foreground(ui::StatusTone::Alarm, true);
}

QColor realtimeLowAlarmBackground()
{
    return ui::StatusColors::background(ui::StatusTone::LowAlarm, true);
}

QColor realtimeLowAlarmForeground()
{
    return ui::StatusColors::foreground(ui::StatusTone::LowAlarm, true);
}

QColor realtimeInvalidBackground()
{
    return ui::StatusColors::background(ui::StatusTone::CommBreak, true);
}

QColor realtimeInvalidForeground()
{
    return ui::StatusColors::foreground(ui::StatusTone::CommBreak, true);
}

void applyRealtimeChrome(QApplication *application)
{
    ui::Palette::apply(application);
}

void styleRealtimeTable(QTableView *view)
{
    if (view == 0) {
        return;
    }
    // 表头加粗、用面板色底，与数据行分开；数据行沿用共享调色板的 Base / AlternateBase。
    QHeaderView *header = view->horizontalHeader();
    QPalette headerPalette = header->palette();
    headerPalette.setColor(QPalette::Button, ui::Palette::panel());
    headerPalette.setColor(QPalette::Window, ui::Palette::panel());
    headerPalette.setColor(QPalette::ButtonText, ui::Palette::text());
    header->setPalette(headerPalette);
    header->setFont(ui::Metrics::font(ui::Metrics::bodyPointSize(), true));
}

void styleRealtimeButton(QPushButton *button, RealtimeButtonRole role)
{
    if (button == 0) {
        return;
    }
    // 三种角色与 arp_ui::CommandButton 一致：执行是主操作，选择是次要操作，撤销用琥珀色提醒。
    QPalette palette = button->palette();
    QFont font = button->font();
    switch (role) {
    case RealtimeButtonRole::Select:
        palette.setColor(QPalette::ButtonText, QColor(158, 195, 230));
        font.setBold(true);
        break;
    case RealtimeButtonRole::Execute:
        palette.setColor(QPalette::Button, ui::Palette::accent());
        palette.setColor(QPalette::ButtonText, QColor(255, 255, 255));
        font.setBold(true);
        break;
    case RealtimeButtonRole::Cancel:
        palette.setColor(QPalette::Button, QColor(58, 47, 31));
        palette.setColor(QPalette::ButtonText, QColor(255, 210, 122));
        break;
    }
    button->setPalette(palette);
    button->setFont(font);
}

} // namespace arp
