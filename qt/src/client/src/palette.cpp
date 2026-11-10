#include "palette.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QApplication>
#include <QPalette>
#include <QWidget>

namespace arp {
namespace client {

// 颜色、字体、间距都取自 arp_ui 的共享定义（深色监控风），这里只做转接，不另写色值。
QColor Palette::paper()
{
    return ui::Palette::window();
}

QColor Palette::surface()
{
    return ui::Palette::base();
}

QColor Palette::altRow()
{
    return ui::Palette::button();
}

QColor Palette::ink()
{
    return ui::Palette::text();
}

QColor Palette::alarmBg()
{
    return ui::StatusColors::background(ui::StatusTone::Alarm, true);
}

QColor Palette::alarmFg()
{
    return ui::StatusColors::foreground(ui::StatusTone::Alarm, true);
}

QColor Palette::lowBg()
{
    return ui::StatusColors::background(ui::StatusTone::LowAlarm, true);
}

QColor Palette::lowFg()
{
    return ui::StatusColors::foreground(ui::StatusTone::LowAlarm, true);
}

QColor Palette::maintBg()
{
    return ui::StatusColors::background(ui::StatusTone::Maintenance, true);
}

QColor Palette::maintFg()
{
    return ui::StatusColors::foreground(ui::StatusTone::Maintenance, true);
}

int Palette::gap()
{
    return ui::Metrics::gap();
}

QString Palette::fontFamily()
{
    return ui::Metrics::fontFamily();
}

void Palette::apply(QApplication *app)
{
    ui::Palette::apply(app);
}

void Palette::tone(QWidget *widget, const QColor &bg, const QColor &fg, bool on)
{
    if (widget == nullptr) {
        return;
    }
    if (!on) {
        widget->setAutoFillBackground(false);
        widget->setPalette(QApplication::palette());
        widget->update();
        return;
    }
    widget->setAutoFillBackground(true);
    QPalette palette = QApplication::palette();
    palette.setColor(QPalette::Window, bg);
    palette.setColor(QPalette::WindowText, fg);
    // 底栏「告警」是可点击的扁平按钮，文字走 ButtonText，底色走 Window（autoFillBackground）。
    palette.setColor(QPalette::Button, bg);
    palette.setColor(QPalette::ButtonText, fg);
    widget->setPalette(palette);
    widget->update();
}

} // namespace client
} // namespace arp
