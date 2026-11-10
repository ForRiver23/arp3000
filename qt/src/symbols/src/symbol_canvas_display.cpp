#include "arp/symbols/symbol_canvas_display.h"

#include "arp/symbols/symbol_catalog.h"

namespace arp
{
namespace symbols
{

namespace
{

const qint64 kPolColor = 1;
const qint64 kPolFlash = 2;
const qint64 kPolVisibility = 3;
const qint64 kPolMultistate = 4;

} // namespace

SYMBOLGRPINFO SymbolCanvasDisplay::groupForGrpId(qint64 grpId)
{
    const QList<SYMBOLGRPINFO> groups = SymbolCatalog::builtinGroups();
    for (int i = 0; i < groups.size(); ++i) {
        if (groups.at(i).GRPID == grpId) {
            return groups.at(i);
        }
    }
    return SYMBOLGRPINFO();
}

SYMBOLGRPINFO SymbolCanvasDisplay::groupForSymbol(const SYMBOLFILEINFO &file)
{
    return groupForGrpId(file.GRPID);
}

QVector<SYMBOLGRPPOLICYINFO> SymbolCanvasDisplay::policiesForGroup(qint64 grpId)
{
    QVector<SYMBOLGRPPOLICYINFO> out;
    const QList<SYMBOLGRPPOLICYINFO> all = SymbolCatalog::builtinGroupPolicies();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRPID == grpId) {
            out.append(all.at(i));
        }
    }
    return out;
}

QVector<SYMBOLGRPPOLICYINFO> SymbolCanvasDisplay::policiesForSymbol(const SYMBOLFILEINFO &file)
{
    return policiesForGroup(file.GRPID);
}

SYMBOLGRPPOLICYINFO SymbolCanvasDisplay::policyByPolId(qint64 grpId, qint64 polId)
{
    const QVector<SYMBOLGRPPOLICYINFO> list = policiesForGroup(grpId);
    for (int i = 0; i < list.size(); ++i) {
        if (list.at(i).POLID == polId) {
            return list.at(i);
        }
    }
    return SYMBOLGRPPOLICYINFO();
}

qint64 SymbolCanvasDisplay::colorPolicyPolId()
{
    return kPolColor;
}

qint64 SymbolCanvasDisplay::flashPolicyPolId()
{
    return kPolFlash;
}

qint64 SymbolCanvasDisplay::visibilityPolicyPolId()
{
    return kPolVisibility;
}

qint64 SymbolCanvasDisplay::multistatePolicyPolId()
{
    return kPolMultistate;
}

SymbolCanvasPlacement SymbolCanvasDisplay::placementForSymbol(const SYMBOLFILEINFO &file)
{
    SymbolCanvasPlacement placement;
    placement.file = file;
    placement.group = groupForSymbol(file);
    placement.policies = policiesForSymbol(file);
    return placement;
}

SymbolCanvasPlacement SymbolCanvasDisplay::placementForGraId(qint64 graId)
{
    const SYMBOLFILEINFO file = SymbolCatalog::symbolByGraId(graId);
    return placementForSymbol(file);
}

} // namespace symbols
} // namespace arp
