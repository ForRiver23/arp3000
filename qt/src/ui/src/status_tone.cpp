#include "arp/ui/status_tone.h"

#include "arp/ui/palette.h"

#include <QApplication>
#include <QWidget>

namespace arp {
namespace ui {

namespace {

QColor normalBackground()
{
    return QColor(29, 35, 43);
}

QColor normalForeground()
{
    return QColor(216, 224, 234);
}

} // namespace

QColor StatusColors::background(StatusTone tone, bool unrestored)
{
    /* 告警类在已恢复时退回正常色，颜色只提示未复归的告警。 */
    if ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored) {
        return normalBackground();
    }
    switch (tone) {
    case StatusTone::Alarm:
        return QColor(92, 31, 36);
    case StatusTone::LowAlarm:
        return QColor(90, 68, 22);
    case StatusTone::Maintenance:
        return QColor(42, 60, 82);
    case StatusTone::CommBreak:
        return QColor(61, 58, 68);
    case StatusTone::Normal:
        break;
    }
    return normalBackground();
}

QColor StatusColors::foreground(StatusTone tone, bool unrestored)
{
    if ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored) {
        return normalForeground();
    }
    switch (tone) {
    case StatusTone::Alarm:
        return QColor(255, 154, 148);
    case StatusTone::LowAlarm:
        return QColor(255, 210, 122);
    case StatusTone::Maintenance:
        return QColor(158, 195, 230);
    case StatusTone::CommBreak:
        return QColor(195, 184, 217);
    case StatusTone::Normal:
        break;
    }
    return normalForeground();
}

QColor StatusColors::paperBackground(StatusTone tone, bool unrestored)
{
    const QColor normal(255, 255, 255);
    if ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored) {
        return normal;
    }
    switch (tone) {
    case StatusTone::Alarm:
        return QColor(255, 214, 214);
    case StatusTone::LowAlarm:
        return QColor(255, 236, 179);
    case StatusTone::Maintenance:
        return QColor(214, 230, 247);
    case StatusTone::CommBreak:
        return QColor(228, 224, 236);
    case StatusTone::Normal:
        break;
    }
    return normal;
}

QColor StatusColors::paperForeground(StatusTone tone, bool unrestored)
{
    const QColor normal(0, 0, 0);
    if ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored) {
        return normal;
    }
    switch (tone) {
    case StatusTone::Alarm:
        return QColor(170, 0, 0);
    case StatusTone::LowAlarm:
        return QColor(122, 78, 0);
    case StatusTone::Maintenance:
        return QColor(20, 70, 130);
    case StatusTone::CommBreak:
        return QColor(80, 60, 110);
    case StatusTone::Normal:
        break;
    }
    return normal;
}

QColor StatusColors::background(const QPalette &palette, StatusTone tone, bool unrestored)
{
    return Palette::isPaper(palette) ? paperBackground(tone, unrestored) : background(tone, unrestored);
}

QColor StatusColors::foreground(const QPalette &palette, StatusTone tone, bool unrestored)
{
    return Palette::isPaper(palette) ? paperForeground(tone, unrestored) : foreground(tone, unrestored);
}

void StatusColors::apply(QWidget *widget, StatusTone tone, bool unrestored)
{
    if (widget == nullptr) {
        return;
    }
    const bool plain = tone == StatusTone::Normal
                       || ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored);
    if (plain) {
        widget->setAutoFillBackground(false);
        widget->setPalette(QPalette());
        widget->update();
        return;
    }
    const QWidget *parent = widget->parentWidget();
    QPalette palette = parent != nullptr ? parent->palette() : QApplication::palette(widget);
    const QColor back = background(palette, tone, unrestored);
    const QColor fore = foreground(palette, tone, unrestored);
    // 标签用 Window/WindowText，扁平按钮的字走 ButtonText、底走 Button。
    palette.setColor(QPalette::Window, back);
    palette.setColor(QPalette::Button, back);
    palette.setColor(QPalette::WindowText, fore);
    palette.setColor(QPalette::ButtonText, fore);
    widget->setAutoFillBackground(true);
    widget->setPalette(palette);
    widget->update();
}

QColor StatusColors::lamp(bool alarming)
{
    return alarming ? QColor(230, 0, 0) : QColor(0, 200, 0);
}

} // namespace ui
} // namespace arp
