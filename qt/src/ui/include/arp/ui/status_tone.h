#ifndef ARP_UI_STATUS_TONE_H
#define ARP_UI_STATUS_TONE_H

#include "arp/ui/export.h"

#include <QColor>
#include <QPalette>

class QWidget;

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

class ARP_UI_EXPORT StatusColors {
public:
    static QColor background(StatusTone tone, bool unrestored);
    static QColor foreground(StatusTone tone, bool unrestored);

    /* 白底界面（Palette::paperPalette）上的同一组状态色：浅底深字。 */
    static QColor paperBackground(StatusTone tone, bool unrestored);
    static QColor paperForeground(StatusTone tone, bool unrestored);

    /* 按调色板的明暗取对应的一组（Palette::isPaper）。表格模型等拿不到控件的地方用应用调色板。 */
    static QColor background(const QPalette &palette, StatusTone tone, bool unrestored);
    static QColor foreground(const QPalette &palette, StatusTone tone, bool unrestored);

    /* 给标签、按钮这类控件着状态色（底色和字色）。正常或告警已复归时恢复继承的调色板，不留底色。
     * 各模块的状态提示都用它，不再各自写 setPalette。 */
    static void apply(QWidget *widget, StatusTone tone, bool unrestored = true);

    /* 界面上的状态灯（告警框分类页签等）：有未确认为红，否则为绿。画面里的信号灯另见 SymbolColors。 */
    static QColor lamp(bool alarming);
};

} // namespace ui
} // namespace arp

#endif
