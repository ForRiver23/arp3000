#ifndef ARP_UI_SYMBOL_COLORS_H
#define ARP_UI_SYMBOL_COLORS_H

#include <QColor>
#include <QList>
#include <QString>

namespace arp {
namespace ui {

/* 图元与连线的颜色，只在这里定义，绘制代码不写色值。
 * 合、分、不定三色是遥信位置色：合闸红、分闸绿、不定品红，与 StatusTone 的告警类无关。
 * 电压等级配色不是数据库列。STDVOLTAGETYPE 只有 VOLTAGEID、VOLTAGENAME、TAGINFO，没有颜色列，
 * 这一组颜色是本项目约定。 */
class SymbolColors {
public:
    // 墨色。onDark 为真时用于深色底（浅色线条），否则用于浅色底（深色线条）。
    static QColor ink(bool onDark);
    static QColor wire(bool onDark);
    static QColor closed();
    static QColor open();
    static QColor indeterminate();

    // 额定电压（千伏）对应的颜色，表和出处见 docs/ui/sld-style.md 第 3 节。表外的电压返回无效色。
    static bool hasVoltage(double kv);
    static QColor voltage(double kv);
    // 配色表里的电压等级（千伏），从高到低。电压等级下拉框按它列。
    static QList<double> voltageLevels();
    // 电压等级的文字：35kV、0.4kV。
    static QString voltageName(double kv);
};

} // namespace ui
} // namespace arp

#endif
