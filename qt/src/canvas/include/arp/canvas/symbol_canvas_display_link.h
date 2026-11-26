#ifndef ARP_CANVAS_SYMBOL_CANVAS_DISPLAY_LINK_H
#define ARP_CANVAS_SYMBOL_CANVAS_DISPLAY_LINK_H

#include "arp/canvas/export.h"

// 画布状态外观走 PR #11 SymbolCanvasDisplay 的 POLID 约定：
// 1 变色、2 闪烁、3 显隐、4 多态替换。
// 本分支未编入 arp_symbols 时使用相同类名与取值；头文件已在包含路径上则直接用库里的声明。

#ifndef ARP_SYMBOLS_SYMBOL_CANVAS_DISPLAY_H
namespace arp {
namespace symbols {

class ARP_CANVAS_EXPORT SymbolCanvasDisplay {
public:
    static qint64 colorPolicyPolId() { return 1; }
    static qint64 flashPolicyPolId() { return 2; }
    static qint64 visibilityPolicyPolId() { return 3; }
    static qint64 multistatePolicyPolId() { return 4; }
};

} // namespace symbols
} // namespace arp
#endif

#endif
