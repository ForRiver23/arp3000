#include "symbol_catalog.h"

#include "symbol_equip_align.h"
#include "symbol_schema_defaults.h"

namespace arp
{
namespace symbols
{

namespace
{

STDEQUIPTYPE makeStdEquipType(qint64 equipTypeId,
                              const QString &equipTypeName,
                              const QString &tagInfo,
                              const QString &shortName)
{
    STDEQUIPTYPE row;
    row.EQUIPTYPEID = equipTypeId;
    row.EQUIPTYPENAME = equipTypeName;
    row.TAGINFO = tagInfo;
    row.ISPRINT = 0;
    row.ISDOWNTOKEY = 0;
    row.ISGENBAYLAYERRULE = 0;
    row.SHORTOFEQUIPTYPECONTRON = shortName;
    return row;
}

SYMBOLFILEINFO makeSymbol(qint64 graId,
                          const STDEQUIPTYPE &equipType,
                          qint64 grpId,
                          const QString &remark)
{
    SYMBOLFILEINFO row;
    row.GRAID = graId;
    row.GRANAME = equipType.EQUIPTYPENAME;
    row.REMARK = remark;
    row.FILEID = 0;
    row.GRATYPE = equipType.EQUIPTYPEID;
    row.GRPID = grpId;
    return row;
}

bool isPrimaryEquipTypeId(qint64 equipTypeId)
{
    return equipTypeId >= kEquipBreaker && equipTypeId <= kEquipGround;
}

bool isNewEnergyEquipTypeId(qint64 equipTypeId)
{
    return equipTypeId >= kEquipPhotovoltaic && equipTypeId <= kEquipCombinerBox;
}

} // namespace

QList<SYMBOLGRPINFO> SymbolCatalog::builtinGroups()
{
    QList<SYMBOLGRPINFO> list;

    SYMBOLGRPINFO primary;
    primary.GRPID = kGrpPrimary;
    primary.GRPNAME = SymbolCatalog::tr("Primary equipment symbols");
    primary.REMARK = SymbolCatalog::tr(
        "Standard primary wiring symbols; GRATYPE aligns with STDEQUIPTYPE.EQUIPTYPEID");
    list.append(primary);

    SYMBOLGRPINFO newEnergy;
    newEnergy.GRPID = kGrpNewEnergy;
    newEnergy.GRPNAME = SymbolCatalog::tr("New energy symbols");
    newEnergy.REMARK = SymbolCatalog::tr(
        "Photovoltaic, wind turbine, storage, and related new energy symbols");
    list.append(newEnergy);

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

    return list;
}

QList<STDEQUIPTYPE> SymbolCatalog::builtinStdEquipTypes()
{
    QList<STDEQUIPTYPE> list;

    list.append(makeStdEquipType(
        kEquipBreaker,
        QString::fromLatin1("Breaker"),
        schemaPrimaryTag(),
        QString::fromLatin1("CB")));
    list.append(makeStdEquipType(
        kEquipDisconnector,
        QString::fromLatin1("Disconnector"),
        schemaPrimaryTag(),
        QString::fromLatin1("DS")));
    list.append(makeStdEquipType(
        kEquipTransformer,
        QString::fromLatin1("Transformer"),
        schemaPrimaryTag(),
        QString::fromLatin1("TF")));
    list.append(makeStdEquipType(
        kEquipBusbar,
        QString::fromLatin1("Busbar"),
        schemaPrimaryTag(),
        QString::fromLatin1("BUS")));
    list.append(makeStdEquipType(
        kEquipGround,
        QString::fromLatin1("Ground"),
        schemaPrimaryTag(),
        QString::fromLatin1("GND")));

    list.append(makeStdEquipType(
        kEquipPhotovoltaic,
        QString::fromLatin1("Photovoltaic"),
        schemaNewEnergyTag(),
        QString::fromLatin1("PV")));
    list.append(makeStdEquipType(
        kEquipWindTurbine,
        QString::fromLatin1("Wind turbine"),
        schemaNewEnergyTag(),
        QString::fromLatin1("WT")));
    list.append(makeStdEquipType(
        kEquipEnergyStorage,
        QString::fromLatin1("Energy storage"),
        schemaNewEnergyTag(),
        QString::fromLatin1("ES")));
    list.append(makeStdEquipType(
        kEquipInverter,
        QString::fromLatin1("Inverter"),
        schemaNewEnergyTag(),
        QString::fromLatin1("INV")));
    list.append(makeStdEquipType(
        kEquipSvgReactive,
        QString::fromLatin1("SVG reactive"),
        schemaNewEnergyTag(),
        QString::fromLatin1("SVG")));
    list.append(makeStdEquipType(
        kEquipBoxTransformer,
        QString::fromLatin1("Box transformer"),
        schemaNewEnergyTag(),
        QString::fromLatin1("BOX")));
    list.append(makeStdEquipType(
        kEquipCombinerBox,
        QString::fromLatin1("Combiner box"),
        schemaNewEnergyTag(),
        QString::fromLatin1("CBOX")));

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinSymbolFiles()
{
    QList<SYMBOLFILEINFO> list;
    const QList<STDEQUIPTYPE> types = builtinStdEquipTypes();

    const qint64 basePrimary = 1001;
    int primaryIndex = 0;
    const qint64 baseNewEnergy = 2001;
    int newEnergyIndex = 0;

    for (int i = 0; i < types.size(); ++i) {
        const STDEQUIPTYPE &t = types.at(i);
        qint64 graId = 0;
        qint64 grpId = 0;
        const QString fileRemark = SymbolCatalog::tr("STDEQUIPTYPE.EQUIPTYPEID=%1")
            .arg(t.EQUIPTYPEID);
        if (isPrimaryEquipTypeId(t.EQUIPTYPEID)) {
            graId = basePrimary + primaryIndex;
            grpId = kGrpPrimary;
            ++primaryIndex;
        } else if (isNewEnergyEquipTypeId(t.EQUIPTYPEID)) {
            graId = baseNewEnergy + newEnergyIndex;
            grpId = kGrpNewEnergy;
            ++newEnergyIndex;
        } else {
            continue;
        }
        list.append(makeSymbol(graId, t, grpId, fileRemark));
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

SYMBOLFILEINFO SymbolCatalog::symbolByEquipType(qint64 equipType)
{
    SYMBOLFILEINFO empty;
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRATYPE == equipType) {
            return all.at(i);
        }
    }
    return empty;
}

SYMBOLFILEINFO SymbolCatalog::symbolByGraId(qint64 graId)
{
    SYMBOLFILEINFO empty;
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRAID == graId) {
            return all.at(i);
        }
    }
    return empty;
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
