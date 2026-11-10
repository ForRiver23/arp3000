#include "palette.h"

#include "arp/ui/metrics.h"
#include "arp/ui/palette.h"
#include "arp/ui/status_tone.h"

#include <QApplication>
#include <QFont>
#include <QFontDatabase>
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

QPalette barPalette()
{
    QPalette palette;
    const QColor white(255, 255, 255);
    const QColor black(0, 0, 0);
    palette.setColor(QPalette::Window, white);
    palette.setColor(QPalette::WindowText, black);
    palette.setColor(QPalette::Base, white);
    palette.setColor(QPalette::AlternateBase, white);
    palette.setColor(QPalette::Text, black);
    palette.setColor(QPalette::Button, white);
    palette.setColor(QPalette::ButtonText, black);
    palette.setColor(QPalette::Highlight, QColor(220, 220, 220));
    palette.setColor(QPalette::HighlightedText, black);
    palette.setColor(QPalette::Mid, QColor(180, 180, 180));
    palette.setColor(QPalette::Dark, QColor(160, 160, 160));
    palette.setColor(QPalette::Light, white);
    palette.setColor(QPalette::Shadow, QColor(180, 180, 180));
    return palette;
}

/* 时钟按 NS3000 任务栏的样子：黑底亮绿字。 */
QColor clockInk()
{
    return QColor(0, 230, 0);
}

void Palette::apply(QApplication *app)
{
    ui::Palette::apply(app);
}

void Palette::applyBar(QWidget *widget)
{
    if (widget == nullptr) {
        return;
    }
    widget->setAutoFillBackground(true);
    widget->setPalette(barPalette());
    widget->update();
}

void Palette::applyClock(QWidget *widget)
{
    if (widget == nullptr) {
        return;
    }
    QPalette palette = barPalette();
    palette.setColor(QPalette::Window, QColor(0, 0, 0));
    palette.setColor(QPalette::WindowText, clockInk());
    palette.setColor(QPalette::Text, clockInk());
    widget->setAutoFillBackground(true);
    widget->setPalette(palette);
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setBold(true);
    font.setPointSize(ui::Metrics::bodyPointSize() + 2);
    widget->setFont(font);
    widget->update();
}

void Palette::tone(QWidget *widget, const QColor &bg, const QColor &fg, bool on)
{
    if (widget == nullptr) {
        return;
    }
    if (!on) {
        applyBar(widget);
        widget->setAutoFillBackground(false);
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
