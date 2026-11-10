#ifndef ARP_UI_STATUS_TONE_H
#define ARP_UI_STATUS_TONE_H

#include <QColor>

namespace arp {
namespace ui {

/* 状态色的语义类别。告警类只在未复归时着色；已恢复的告警回到正常色。 */
enum class StatusTone {
    Normal,
    Alarm,
    LowAlarm,
    Maintenance,
    CommBreak
};

class StatusColors {
public:
    static QColor background(StatusTone tone, bool unrestored);
    static QColor foreground(StatusTone tone, bool unrestored);

    /* 白底界面（Palette::paperPalette）上的同一组状态色：浅底深字。 */
    static QColor paperBackground(StatusTone tone, bool unrestored);
    static QColor paperForeground(StatusTone tone, bool unrestored);
};

} // namespace ui
} // namespace arp

#endif
