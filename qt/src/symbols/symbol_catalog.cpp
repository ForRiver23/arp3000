#include "symbol_catalog.h"

#include "symbol_equip_align.h"

namespace arp
{
namespace symbols
{

namespace
{

SYMBOLFILEINFO makeSymbol(qint64 graId,
                          const QString &graName,
                          const QString &remark,
                          qint64 equipType,
                          qint64 grpId)
{
    SYMBOLFILEINFO row;
    row.GRAID = graId;
    row.GRANAME = graName;
    row.REMARK = remark;
    row.FILEID = 0;
    row.GRATYPE = equipType;
    row.GRPID = grpId;
    return row;
}

} // namespace

QList<SYMBOLGRPINFO> SymbolCatalog::builtinGroups()
{
    QList<SYMBOLGRPINFO> list;

    SYMBOLGRPINFO primary;
    primary.GRPID = kGrpPrimary;
    primary.GRPNAME = QString::fromUtf8("一次图元");
    primary.REMARK = QString::fromUtf8("行业一次接线常用图元；设备类型对齐 STDEQUIPTYPE、CFGEQUIP.EQUIPTYPE");
    list.append(primary);

    SYMBOLGRPINFO newEnergy;
    newEnergy.GRPID = kGrpNewEnergy;
    newEnergy.GRPNAME = QString::fromUtf8("新能源图元");
    newEnergy.REMARK = QString::fromUtf8("光伏、风机、储能等新能源专用图元分组");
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
    p1.REMARK = QString::fromUtf8("一次图元组缺省浏览策略");
    list.append(p1);

    SYMBOLGRPPOLICYINFO p2;
    p2.ID = 2;
    p2.GRPID = kGrpNewEnergy;
    p2.POLID = 0;
    p2.REMARK = QString::fromUtf8("新能源图元组缺省浏览策略");
    list.append(p2);

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinSymbolFiles()
{
    QList<SYMBOLFILEINFO> list;

    const qint64 basePrimary = 1001;
    list.append(makeSymbol(
        basePrimary + 0,
        QString::fromUtf8("断路器"),
        QString::fromUtf8("一次设备类型：断路器"),
        kEquipBreaker,
        kGrpPrimary));
    list.append(makeSymbol(
        basePrimary + 1,
        QString::fromUtf8("隔离开关"),
        QString::fromUtf8("一次设备类型：隔离开关"),
        kEquipDisconnector,
        kGrpPrimary));
    list.append(makeSymbol(
        basePrimary + 2,
        QString::fromUtf8("变压器"),
        QString::fromUtf8("一次设备类型：变压器"),
        kEquipTransformer,
        kGrpPrimary));
    list.append(makeSymbol(
        basePrimary + 3,
        QString::fromUtf8("母线"),
        QString::fromUtf8("一次设备类型：母线"),
        kEquipBusbar,
        kGrpPrimary));
    list.append(makeSymbol(
        basePrimary + 4,
        QString::fromUtf8("接地"),
        QString::fromUtf8("一次设备类型：接地"),
        kEquipGround,
        kGrpPrimary));

    const qint64 baseNewEnergy = 2001;
    list.append(makeSymbol(
        baseNewEnergy + 0,
        QString::fromUtf8("光伏"),
        QString::fromUtf8("新能源设备类型：光伏"),
        kEquipPhotovoltaic,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 1,
        QString::fromUtf8("风机"),
        QString::fromUtf8("新能源设备类型：风机"),
        kEquipWindTurbine,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 2,
        QString::fromUtf8("储能"),
        QString::fromUtf8("新能源设备类型：储能"),
        kEquipEnergyStorage,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 3,
        QString::fromUtf8("逆变器"),
        QString::fromUtf8("新能源设备类型：逆变器"),
        kEquipInverter,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 4,
        QString::fromUtf8("SVG无功"),
        QString::fromUtf8("新能源设备类型：SVG 无功补偿"),
        kEquipSvgReactive,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 5,
        QString::fromUtf8("箱变"),
        QString::fromUtf8("新能源设备类型：箱式变电站"),
        kEquipBoxTransformer,
        kGrpNewEnergy));
    list.append(makeSymbol(
        baseNewEnergy + 6,
        QString::fromUtf8("汇流箱"),
        QString::fromUtf8("新能源设备类型：汇流箱"),
        kEquipCombinerBox,
        kGrpNewEnergy));

    return list;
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

} // namespace symbols
} // namespace arp
