#ifndef ARP_SYMBOLS_SYMBOL_RENDERER_H
#define ARP_SYMBOLS_SYMBOL_RENDERER_H

#include "arp/symbols/symbol_kind.h"

#include <QRectF>
#include <QString>

class QPainter;

namespace arp {
namespace symbols {

// 绘制环境。缺省是浅色底，与现有画布和 draw 的白底一致；监控风深色底传 onDark。
struct SymbolLook
{
    SymbolLook() : onDark(false), voltageKv(0.0) {}

    bool onDark;
    // 母线按额定电压着色（千伏）。0 表示不着色，用墨色。只对 SymbolKindBusbar 生效。
    double voltageKv;
};

// 矢量绘制。全部用 QPainterPath、直线、弧线和圆，不用位图，不用框加文字代替图形。
// 图形按 GB/T 4728 的电气简图符号和厂站监控画面的惯例画。
class SymbolRenderer
{
public:
    // 把种类 kind 在状态 state 下画进 rect。rect 的宽高按设计坐标 0 到 100 拉伸，端子坐标与之对应。
    // 目录型图元（远方就地、遥测显示等）只画其中的标注图形，外框与名称由调用方画。
    static void paint(QPainter *painter,
                      SymbolKind kind,
                      SymbolState state,
                      const QRectF &rect,
                      const SymbolLook &look = SymbolLook());

    // 名称标注，单独画，不属于图形本身。调用方决定是否显示。文字放不下时缩小或换行。
    static void paintName(QPainter *painter,
                          const QRectF &rect,
                          const QString &name,
                          const SymbolLook &look = SymbolLook());

    // 是否为目录型标注图元（远方就地、遥测显示等）。
    static bool isCatalogMark(SymbolKind kind);
};

} // namespace symbols
} // namespace arp

#endif
