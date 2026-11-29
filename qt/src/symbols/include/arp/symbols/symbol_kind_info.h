#ifndef ARP_SYMBOLS_SYMBOL_KIND_INFO_H
#define ARP_SYMBOLS_SYMBOL_KIND_INFO_H

#include "arp/symbols/export.h"

#include "arp/symbols/symbol_kind.h"

#include <QList>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector>

namespace arp {
namespace symbols {

// 端子：接线点在包围盒内的归一化坐标（左上为 0,0，右下为 1,1），以及元件向外的单位方向。
// 连线从端子沿 dir 方向伸出一小段，再正交走线，所以 dir 必须是轴向的单位向量。
struct SymbolTerminal
{
    QPointF pos;
    QPointF dir;
};

// 一个图元种类的全部静态信息。这是图元种类的唯一定义：编号、名称、默认尺寸、端子、状态数都在这里。
struct SymbolKindInfo
{
    SymbolKind kind = SymbolKindNone; // 种类，即 SYMBOLFILEINFO.GRAID
    int graType = 0;                  // SYMBOLFILEINFO.GRATYPE，目录项为 0
    qint64 grpId = 0;                 // SYMBOLFILEINFO.GRPID
    QString name;                     // SYMBOLFILEINFO.GRANAME 缺省名称，中文，直接展示
    QString remark;                   // SYMBOLFILEINFO.REMARK 缺省备注
    QString shortName;                // STDEQUIPTYPE.SHORTOFEQUIPTYPECONTRON 缺省简称，空表示无
    QSizeF size;                      // 默认包围盒，场景单位
    int stateCount = 1;               // 状态数：有分、合、不定三个位置态的为 3，其余为 1
    QVector<SymbolTerminal> terminals; // 端子表，下标即画布连线里的端口号。无电气连接的图元为空
    SymbolKind baseKind = SymbolKindNone; // 横向图元对应的竖向种类（同一设备类型）；其余等于 kind
};

class ARP_SYMBOLS_EXPORT SymbolKindTable
{
public:
    // 全部种类，顺序稳定，与 SYMBOLFILEINFO 的目录顺序一致。
    static QList<SymbolKindInfo> all();
    // 查不到时返回 kind 为 SymbolKindNone 的空项。
    static SymbolKindInfo info(SymbolKind kind);
    static bool contains(SymbolKind kind);
    // 设备意义上的种类：横向图元返回对应的竖向种类，其余返回自己；查不到返回 SymbolKindNone。
    // 按种类认开关、手车、变压器的地方都用它，横竖一视同仁。
    static SymbolKind baseKind(qint64 graId);
    // 编辑画面和图元库里画这个种类用的状态（用户 2026-11-17「元件应该默认在编辑时显示分的颜色」）：
    // 有分、合位置的（开关、压板、五防、投入退出）按「分」画（绿），其余按 Normal。
    static SymbolState editState(SymbolKind kind);
    // 变压器的绕组数（画接线方式用）：双绕组、站用变、接地变、有载调压、自耦为 2，三绕组、
    // 双分裂为 3（双分裂的 1、2 是两路分裂的低压绕组），其余 0。
    static int windingCount(SymbolKind kind);
};

} // namespace symbols
} // namespace arp

#endif
