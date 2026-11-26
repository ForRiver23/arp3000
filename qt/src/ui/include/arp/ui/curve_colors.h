#ifndef ARP_UI_CURVE_COLORS_H
#define ARP_UI_CURVE_COLORS_H

#include "arp/ui/export.h"

#include <QColor>

namespace arp {
namespace ui {

/* 曲线色组（docs/ui/curve-query.md 第 4.2 节）：8 色，按加入顺序取，白底上对比度不低于 3:1，避开
 * 合红、分绿、通讯中断提示的淡紫和告警暗金。超过 8 条时循环。 */
class ARP_UI_EXPORT CurveColors {
public:
    static int count();
    static QColor color(int index);
};

}  // namespace ui
}  // namespace arp

#endif
