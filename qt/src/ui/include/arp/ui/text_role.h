#ifndef ARP_UI_TEXT_ROLE_H
#define ARP_UI_TEXT_ROLE_H

#include "arp/ui/export.h"

class QWidget;

namespace arp {
namespace ui {

/* 文字的角色：分节标题加粗；说明、提示和只读的地址类字段用弱化色。
 * 替代各模块 QSS 里按 role/class 属性选择的写法。 */
enum class TextRole {
    Title,
    Hint
};

class ARP_UI_EXPORT TextRoles {
public:
    static void apply(QWidget *widget, TextRole role);
};

} // namespace ui
} // namespace arp

#endif
