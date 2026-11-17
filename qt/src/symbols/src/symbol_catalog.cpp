#include "arp/symbols/symbol_catalog.h"

#include "arp/symbols/symbol_kind_info.h"

namespace arp
{
namespace symbols
{

namespace
{

// STDEQUIPTYPE.TAGINFO 的缺省标签。与 draw 样例和库里的描述列一致。
QString primaryTag()
{
    return QString::fromLatin1("primary");
}

QString newEnergyTag()
{
    return QString::fromLatin1("new_energy");
}

STDEQUIPTYPE makeStdEquipType(const SymbolKindInfo &info)
{
    STDEQUIPTYPE row;
    row.EQUIPTYPEID = info.kind;
    row.EQUIPTYPENAME = info.name;
    row.TAGINFO = info.grpId == kGrpNewEnergy ? newEnergyTag() : primaryTag();
    row.ISPRINT = 0;
    row.ISDOWNTOKEY = 0;
    row.ISGENBAYLAYERRULE = 0;
    row.SHORTOFEQUIPTYPECONTRON = info.shortName;
    return row;
}

SYMBOLFILEINFO makeSymbolFile(const SymbolKindInfo &info)
{
    SYMBOLFILEINFO row;
    row.GRAID = info.kind;
    row.GRANAME = info.name;
    row.REMARK = info.remark;
    row.FILEID = 0;
    row.GRATYPE = info.graType;
    row.GRPID = info.grpId;
    return row;
}

bool isEquipmentGroup(qint64 grpId)
{
    return grpId == kGrpPrimary || grpId == kGrpNewEnergy;
}

} // namespace

QList<SYMBOLGRPINFO> SymbolCatalog::builtinGroups()
{
    QList<SYMBOLGRPINFO> list;

    SYMBOLGRPINFO primary;
    primary.GRPID = kGrpPrimary;
    primary.GRPNAME = SymbolCatalog::tr("一次设备");
    primary.REMARK = SymbolCatalog::tr(
        "Standard primary wiring symbols; GRATYPE equals GRAID for shape symbols");
    list.append(primary);

    SYMBOLGRPINFO newEnergy;
    newEnergy.GRPID = kGrpNewEnergy;
    newEnergy.GRPNAME = SymbolCatalog::tr("新能源");
    newEnergy.REMARK = SymbolCatalog::tr(
        "Photovoltaic, wind turbine, storage, and related new energy symbols");
    list.append(newEnergy);

    SYMBOLGRPINFO curveStat;
    curveStat.GRPID = kGrpCurveStat;
    curveStat.GRPNAME = QString::fromUtf8("曲线统计");
    curveStat.REMARK = SymbolCatalog::tr(
        "Real-time/historical curves and statistical charts (bar, max, min, average)");
    list.append(curveStat);

    SYMBOLGRPINFO secondary;
    secondary.GRPID = kGrpSecondary;
    secondary.GRPNAME = QString::fromUtf8("二次");
    secondary.REMARK = SymbolCatalog::tr(
        "Annunciator panel, signal lamps, soft/hard straps (secondary group)");
    list.append(secondary);

    SYMBOLGRPINFO runStatus;
    runStatus.GRPID = kGrpRunStatus;
    runStatus.GRPNAME = QString::fromUtf8("运行状态");
    runStatus.REMARK = SymbolCatalog::tr("Remote/local and network status marks, GRATYPE 0");
    list.append(runStatus);

    SYMBOLGRPINFO fourRemote;
    fourRemote.GRPID = kGrpFourRemote;
    fourRemote.GRPNAME = QString::fromUtf8("四遥显示");
    fourRemote.REMARK = SymbolCatalog::tr("Analog display, remote control and setpoint marks, GRATYPE 0");
    list.append(fourRemote);

    return list;
}

QList<SYMBOLGRPPOLICYINFO> SymbolCatalog::builtinGroupPolicies()
{
    QList<SYMBOLGRPPOLICYINFO> list;

    SYMBOLGRPPOLICYINFO p1;
    p1.ID = 1;
    p1.GRPID = kGrpPrimary;
    p1.POLID = 0;
    p1.REMARK = SymbolCatalog::tr("Default browse policy for primary symbol group");
    list.append(p1);

    SYMBOLGRPPOLICYINFO p2;
    p2.ID = 2;
    p2.GRPID = kGrpNewEnergy;
    p2.POLID = 0;
    p2.REMARK = SymbolCatalog::tr("Default browse policy for new energy symbol group");
    list.append(p2);

    SYMBOLGRPPOLICYINFO p3;
    p3.ID = 3;
    p3.GRPID = kGrpCurveStat;
    p3.POLID = 0;
    p3.REMARK = SymbolCatalog::tr("Default browse policy for curve and statistics symbol group");
    list.append(p3);

    SYMBOLGRPPOLICYINFO p4;
    p4.ID = 4;
    p4.GRPID = kGrpSecondary;
    p4.POLID = 0;
    p4.REMARK = SymbolCatalog::tr("Default browse policy for secondary symbol group");
    list.append(p4);

    // 画布显示策略：变色、闪烁、显隐、多态替换，每组四条。ID 段按组划分。
    const qint64 groups[] = {kGrpPrimary, kGrpNewEnergy, kGrpCurveStat, kGrpSecondary};
    const qint64 bases[] = {10, 20, 30, 40};
    for (int g = 0; g < 4; ++g) {
        for (qint64 pol = 1; pol <= 4; ++pol) {
            SYMBOLGRPPOLICYINFO row;
            row.ID = bases[g] + pol;
            row.GRPID = groups[g];
            row.POLID = pol;
            switch (pol) {
            case 1:
                row.REMARK = SymbolCatalog::tr("Canvas display: color");
                break;
            case 2:
                row.REMARK = SymbolCatalog::tr("Canvas display: flash");
                break;
            case 3:
                row.REMARK = SymbolCatalog::tr("Canvas display: visibility");
                break;
            default:
                row.REMARK = SymbolCatalog::tr("Canvas display: multistate replacement");
                break;
            }
            list.append(row);
        }
    }

    return list;
}

QList<STDEQUIPTYPE> SymbolCatalog::builtinStdEquipTypes()
{
    QList<STDEQUIPTYPE> list;
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    for (int i = 0; i < kinds.size(); ++i) {
        // 横向图元和竖向的是同一种设备，不另列设备类型。
        if (isEquipmentGroup(kinds.at(i).grpId) && kinds.at(i).baseKind == kinds.at(i).kind) {
            list.append(makeStdEquipType(kinds.at(i)));
        }
    }
    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinSymbolFiles()
{
    QList<SYMBOLFILEINFO> list;
    const QList<SymbolKindInfo> kinds = SymbolKindTable::all();
    for (int i = 0; i < kinds.size(); ++i) {
        list.append(makeSymbolFile(kinds.at(i)));
    }
    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinCurveStatSymbols()
{
    QList<SYMBOLFILEINFO> list;
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRPID == kGrpCurveStat) {
            list.append(all.at(i));
        }
    }
    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinSecondarySymbols()
{
    QList<SYMBOLFILEINFO> list;
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRPID == kGrpSecondary) {
            list.append(all.at(i));
        }
    }
    return list;
}

STDEQUIPTYPE SymbolCatalog::stdEquipTypeById(qint64 equipTypeId)
{
    STDEQUIPTYPE empty;
    const QList<STDEQUIPTYPE> all = builtinStdEquipTypes();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).EQUIPTYPEID == equipTypeId) {
            return all.at(i);
        }
    }
    return empty;
}

QVector<SYMBOLFILEINFO> SymbolCatalog::symbolsInGroup(qint64 grpId)
{
    QVector<SYMBOLFILEINFO> out;
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRPID == grpId) {
            out.append(all.at(i));
        }
    }
    return out;
}

// STDEQUIPTYPE.EQUIPTYPEID 与 GRATYPE 取同值，所以一次、新能源目录项即设备类型。
SYMBOLFILEINFO SymbolCatalog::symbolByEquipType(qint64 equipType)
{
    SYMBOLFILEINFO empty;
    const SymbolKindInfo info = SymbolKindTable::info(static_cast<SymbolKind>(equipType));
    if (info.kind == SymbolKindNone || !isEquipmentGroup(info.grpId)) {
        return empty;
    }
    return makeSymbolFile(info);
}

// GRATYPE 为 0 的目录项不按类型码查，否则会命中第一个无类型的标注图元。
SYMBOLFILEINFO SymbolCatalog::symbolByGraType(qint64 graType)
{
    SYMBOLFILEINFO empty;
    if (graType == 0) {
        return empty;
    }
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRATYPE == graType) {
            return all.at(i);
        }
    }
    return empty;
}

SYMBOLFILEINFO SymbolCatalog::symbolByGraId(qint64 graId)
{
    SYMBOLFILEINFO empty;
    const SymbolKindInfo info = SymbolKindTable::info(static_cast<SymbolKind>(graId));
    if (info.kind == SymbolKindNone) {
        return empty;
    }
    return makeSymbolFile(info);
}

QString SymbolCatalog::symbolDisplayName(const SYMBOLFILEINFO &row)
{
    return row.GRANAME;
}

QString SymbolCatalog::equipTypeDisplayName(const STDEQUIPTYPE &row)
{
    return row.EQUIPTYPENAME;
}

} // namespace symbols
} // namespace arp
