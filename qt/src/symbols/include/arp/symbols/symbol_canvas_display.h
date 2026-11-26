#ifndef ARP_SYMBOLS_SYMBOL_CANVAS_DISPLAY_H
#define ARP_SYMBOLS_SYMBOL_CANVAS_DISPLAY_H

#include "arp/symbols/export.h"

#include "symbol_tables.h"

#include <QVector>

namespace arp
{
namespace symbols
{

// 将 SYMBOLGRPINFO、SYMBOLGRPPOLICYINFO 已有列只读暴露给画布（变色/闪烁/显隐/多态）。
// 不建决策规则表，不含配置向导；画布据 POLID、REMARK 与实时点值自行渲染。
struct SymbolCanvasPlacement
{
    SYMBOLFILEINFO file;
    SYMBOLGRPINFO group;
    QVector<SYMBOLGRPPOLICYINFO> policies;
};

class ARP_SYMBOLS_EXPORT SymbolCanvasDisplay
{
public:
    static SYMBOLGRPINFO groupForGrpId(qint64 grpId);
    static SYMBOLGRPINFO groupForSymbol(const SYMBOLFILEINFO &file);

    static QVector<SYMBOLGRPPOLICYINFO> policiesForGroup(qint64 grpId);
    static QVector<SYMBOLGRPPOLICYINFO> policiesForSymbol(const SYMBOLFILEINFO &file);

    static SYMBOLGRPPOLICYINFO policyByPolId(qint64 grpId, qint64 polId);

    // POLID：SYMBOLGRPPOLICYINFO 已有策略标识，供画布区分变色/闪烁/显隐/多态策略行。
    static qint64 colorPolicyPolId();
    static qint64 flashPolicyPolId();
    static qint64 visibilityPolicyPolId();
    static qint64 multistatePolicyPolId();

    static SymbolCanvasPlacement placementForSymbol(const SYMBOLFILEINFO &file);
    static SymbolCanvasPlacement placementForGraId(qint64 graId);
};

} // namespace symbols
} // namespace arp

#endif
