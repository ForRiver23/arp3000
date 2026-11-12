#include "arp/ui/status_tone.h"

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

QColor StatusColors::lamp(StatusTone tone, bool unrestored)
{
    if ((tone == StatusTone::Alarm || tone == StatusTone::LowAlarm) && !unrestored) {
        tone = StatusTone::Normal;
    }
    switch (tone) {
    case StatusTone::Alarm:
        return QColor(240, 72, 72);
    case StatusTone::LowAlarm:
        return QColor(236, 172, 58);
    case StatusTone::Maintenance:
        return QColor(86, 156, 226);
    case StatusTone::CommBreak:
        return QColor(128, 136, 148);
    case StatusTone::Normal:
        break;
    }
    return QColor(64, 190, 108);
}

} // namespace ui
} // namespace arp
