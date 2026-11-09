#include "symbol_catalog.h"

#include "symbol_equip_align.h"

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
    primary.GRPNAME = SymbolCatalog::tr("一次图元");
    primary.REMARK = SymbolCatalog::tr("行业一次接线标准图元；GRATYPE 对齐 STDEQUIPTYPE.EQUIPTYPEID");
    list.append(primary);

    SYMBOLGRPINFO newEnergy;
    newEnergy.GRPID = kGrpNewEnergy;
    newEnergy.GRPNAME = SymbolCatalog::tr("新能源图元");
    newEnergy.REMARK = SymbolCatalog::tr("光伏、风机、储能等新能源专用图元分组");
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
    p1.REMARK = SymbolCatalog::tr("一次图元组缺省浏览策略");
    list.append(p1);

    SYMBOLGRPPOLICYINFO p2;
    p2.ID = 2;
    p2.GRPID = kGrpNewEnergy;
    p2.POLID = 0;
    p2.REMARK = SymbolCatalog::tr("新能源图元组缺省浏览策略");
    list.append(p2);

    return list;
}

QList<STDEQUIPTYPE> SymbolCatalog::builtinStdEquipTypes()
{
    QList<STDEQUIPTYPE> list;

    list.append(makeStdEquipType(
        kEquipBreaker,
        QString::fromUtf8("断路器"),
        QString::fromUtf8("一次"),
        QString::fromUtf8("CB")));
    list.append(makeStdEquipType(
        kEquipDisconnector,
        QString::fromUtf8("隔离开关"),
        QString::fromUtf8("一次"),
        QString::fromUtf8("DS")));
    list.append(makeStdEquipType(
        kEquipTransformer,
        QString::fromUtf8("变压器"),
        QString::fromUtf8("一次"),
        QString::fromUtf8("TF")));
    list.append(makeStdEquipType(
        kEquipBusbar,
        QString::fromUtf8("母线"),
        QString::fromUtf8("一次"),
        QString::fromUtf8("BUS")));
    list.append(makeStdEquipType(
        kEquipGround,
        QString::fromUtf8("接地"),
        QString::fromUtf8("一次"),
        QString::fromUtf8("GND")));

    list.append(makeStdEquipType(
        kEquipPhotovoltaic,
        QString::fromUtf8("光伏"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("PV")));
    list.append(makeStdEquipType(
        kEquipWindTurbine,
        QString::fromUtf8("风机"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("WT")));
    list.append(makeStdEquipType(
        kEquipEnergyStorage,
        QString::fromUtf8("储能"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("ES")));
    list.append(makeStdEquipType(
        kEquipInverter,
        QString::fromUtf8("逆变器"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("INV")));
    list.append(makeStdEquipType(
        kEquipSvgReactive,
        QString::fromUtf8("SVG无功"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("SVG")));
    list.append(makeStdEquipType(
        kEquipBoxTransformer,
        QString::fromUtf8("箱变"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("BOX")));
    list.append(makeStdEquipType(
        kEquipCombinerBox,
        QString::fromUtf8("汇流箱"),
        QString::fromUtf8("新能源"),
        QString::fromUtf8("CBOX")));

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
