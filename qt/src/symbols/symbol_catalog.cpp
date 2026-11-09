#include "symbol_catalog.h"

#include "symbol_equip_align.h"
#include "symbol_four_remote_align.h"
#include "symbol_curve_align.h"
#include "symbol_run_status_align.h"
#include "symbol_secondary_align.h"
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

SYMBOLFILEINFO makeCatalogSymbol(qint64 graId,
                                 const QString &graName,
                                 qint64 graType,
                                 qint64 grpId,
                                 const QString &remark)
{
    SYMBOLFILEINFO row;
    row.GRAID = graId;
    row.GRANAME = graName;
    row.REMARK = remark;
    row.FILEID = 0;
    row.GRATYPE = graType;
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

bool isCurveStatGraType(qint64 graType)
{
    return graType >= kGraCurveStatFirst && graType <= kGraCurveStatLast;
}

void appendCanvasDisplayPolicies(QList<SYMBOLGRPPOLICYINFO> *list,
                                 qint64 idBase,
                                 qint64 grpId)
{
    SYMBOLGRPPOLICYINFO color;
    color.ID = idBase + 1;
    color.GRPID = grpId;
    color.POLID = 1;
    color.REMARK = SymbolCatalog::tr("Canvas display: color");
    list->append(color);

    SYMBOLGRPPOLICYINFO flash;
    flash.ID = idBase + 2;
    flash.GRPID = grpId;
    flash.POLID = 2;
    flash.REMARK = SymbolCatalog::tr("Canvas display: flash");
    list->append(flash);

    SYMBOLGRPPOLICYINFO visibility;
    visibility.ID = idBase + 3;
    visibility.GRPID = grpId;
    visibility.POLID = 3;
    visibility.REMARK = SymbolCatalog::tr("Canvas display: visibility");
    list->append(visibility);

    SYMBOLGRPPOLICYINFO multistate;
    multistate.ID = idBase + 4;
    multistate.GRPID = grpId;
    multistate.POLID = 4;
    multistate.REMARK = SymbolCatalog::tr("Canvas display: multistate replacement");
    list->append(multistate);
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
    runStatus.REMARK = SymbolCatalog::tr(
        "Remote/local and network status symbols; multistate POLID=4");
    list.append(runStatus);

    SYMBOLGRPINFO fourRemote;
    fourRemote.GRPID = kGrpFourRemote;
    fourRemote.GRPNAME = SymbolCatalog::tr("四遥显示");
    fourRemote.REMARK = SymbolCatalog::tr("遥测、遥控、遥调的目录形状与绑定");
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

    SYMBOLGRPPOLICYINFO p5;
    p5.ID = 5;
    p5.GRPID = kGrpRunStatus;
    p5.POLID = 0;
    p5.REMARK = SymbolCatalog::tr("Default browse policy for run-status symbol group");
    list.append(p5);

    SYMBOLGRPPOLICYINFO remoteLocalStates;
    remoteLocalStates.ID = 6;
    remoteLocalStates.GRPID = kGrpRunStatus;
    remoteLocalStates.POLID = 4;
    remoteLocalStates.REMARK = QString::fromUtf8("GRAID=5001;远方/就地");
    list.append(remoteLocalStates);

    SYMBOLGRPPOLICYINFO netStates;
    netStates.ID = 7;
    netStates.GRPID = kGrpRunStatus;
    netStates.POLID = 4;
    netStates.REMARK = QString::fromUtf8("GRAID=5002;断线/正常");
    list.append(netStates);

    SYMBOLGRPPOLICYINFO p6;
    p6.ID = 8;
    p6.GRPID = kGrpFourRemote;
    p6.POLID = 0;
    p6.REMARK = SymbolCatalog::tr("四遥显示组的缺省浏览");
    list.append(p6);

    SYMBOLGRPPOLICYINFO analogColor;
    analogColor.ID = 9;
    analogColor.GRPID = kGrpFourRemote;
    analogColor.POLID = 1;
    analogColor.REMARK = QString::fromLatin1("GRAID=6001;")
        + SymbolCatalog::tr("按品质变色");
    list.append(analogColor);

    SYMBOLGRPPOLICYINFO controlStates;
    controlStates.ID = 10;
    controlStates.GRPID = kGrpFourRemote;
    controlStates.POLID = 4;
    controlStates.REMARK = QString::fromLatin1("GRAID=6002;")
        + SymbolCatalog::tr("合/分");
    list.append(controlStates);

    SYMBOLGRPPOLICYINFO setpointStates;
    setpointStates.ID = 16;
    setpointStates.GRPID = kGrpFourRemote;
    setpointStates.POLID = 4;
    setpointStates.REMARK = QString::fromLatin1("GRAID=6003;")
        + SymbolCatalog::tr("设定/升/降");
    list.append(setpointStates);

    SYMBOLGRPPOLICYINFO bayDoor;
    bayDoor.ID = 17;
    bayDoor.GRPID = kGrpPrimary;
    bayDoor.POLID = 4;
    bayDoor.REMARK = QString::fromLatin1("GRAID=1510;")
        + SymbolCatalog::tr("开/闭");
    list.append(bayDoor);

    appendCanvasDisplayPolicies(&list, 10, kGrpPrimary);
    appendCanvasDisplayPolicies(&list, 20, kGrpNewEnergy);
    appendCanvasDisplayPolicies(&list, 30, kGrpCurveStat);
    appendCanvasDisplayPolicies(&list, 40, kGrpSecondary);

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinCurveStatSymbols()
{
    QList<SYMBOLFILEINFO> list;

    list.append(makeCatalogSymbol(
        3001,
        QString::fromUtf8("实时曲线"),
        kGraRealtimeCurve,
        kGrpCurveStat,
        SymbolCatalog::tr("Builtin catalog; SYMBOLFILEINFO.GRATYPE=%1").arg(kGraRealtimeCurve)));
    list.append(makeCatalogSymbol(
        3002,
        QString::fromUtf8("历史曲线"),
        kGraHistCurve,
        kGrpCurveStat,
        SymbolCatalog::tr("Builtin catalog; SYMBOLFILEINFO.GRATYPE=%1").arg(kGraHistCurve)));
    list.append(makeCatalogSymbol(
        3003,
        QString::fromUtf8("统计图"),
        kGraStatChart,
        kGrpCurveStat,
        QString::fromUtf8("棒图;最大;最小;平均")));

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinSecondarySymbols()
{
    QList<SYMBOLFILEINFO> list;

    list.append(makeCatalogSymbol(
        kGraAnnunciatorPanel,
        QString::fromUtf8("光字牌"),
        0,
        kGrpSecondary,
        QString::fromUtf8(
            "别名:光子牌;绑:RTDIGITAL.YXID;闪光:RTDIGITAL.ALARMOPENPICID,RTDIGITAL.ALARMCLOSEPICID,RTDIGITAL.ALARMFLAGOPEN,RTDIGITAL.ALARMFLAGCLOSE")));
    list.append(makeCatalogSymbol(
        kGraSignalLamp,
        QString::fromUtf8("信号灯"),
        0,
        kGrpSecondary,
        QString::fromUtf8(
            "绑:RTDIGITAL.YXID;闪光:RTDIGITAL.ALARMOPENPICID,RTDIGITAL.ALARMCLOSEPICID,RTDIGITAL.ALARMFLAGOPEN,RTDIGITAL.ALARMFLAGCLOSE")));
    list.append(makeCatalogSymbol(
        kGraSoftStrap,
        QString::fromUtf8("软压板"),
        0,
        kGrpSecondary,
        QString::fromUtf8("绑:RTDIGITAL.YXID,ARPSET.YSSIGNALID")));
    list.append(makeCatalogSymbol(
        kGraHardStrap,
        QString::fromUtf8("硬压板"),
        0,
        kGrpSecondary,
        QString::fromUtf8("绑:RTDIGITAL.YXID,ARPSET.YSSIGNALID")));

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinRunStatusSymbols()
{
    QList<SYMBOLFILEINFO> list;

    list.append(makeCatalogSymbol(
        kGraRemoteLocal,
        QString::fromUtf8("远方就地"),
        0,
        kGrpRunStatus,
        QString::fromUtf8(
            "多态:远方/就地;POLID=4;绑:SYSINFOTABLE.REMOTELOCALYXID,SYSINFOTABLE.REMOTELOCALLOCK")));
    list.append(makeCatalogSymbol(
        kGraNetStatus,
        QString::fromUtf8("网络状态"),
        0,
        kGrpRunStatus,
        QString::fromUtf8(
            "A/B;态:断线/正常;绑:RTNODEINFO.NODESTATUS,RTNODEINFO.CARD1STATUS,RTNODEINFO.CARD2STATUS,"
            "RTUNITINFO.AYXSTATUS,RTUNITINFO.BYXSTAUTS,RTUNITINFO.ONLINESTATUS")));

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinFourRemoteSymbols()
{
    QList<SYMBOLFILEINFO> list;

    list.append(makeCatalogSymbol(
        kGraAnalogDisplay,
        SymbolCatalog::tr("遥测显示"),
        0,
        kGrpFourRemote,
        QString::fromLatin1(
            "绑:RTANALOG.YCSIGNALID,RTANALOG.REALVALUE,RTANALOG.SIGUNITNAMEID,STDVALUNIT.VALUNITNAME,RTANALOG.STATUS;")
            + SymbolCatalog::tr("显示实时值、单位和品质")));
    list.append(makeCatalogSymbol(
        kGraRemoteControl,
        SymbolCatalog::tr("遥控"),
        0,
        kGrpFourRemote,
        QString::fromLatin1(
            "绑:RTCONTROL.CTRLSIGNALID,RTCONTROL.CLOSEDESCRIPTION,RTCONTROL.TRIPDESCRIPTION;"
            "权限:SYSINFOTABLE.YKOPERCHECK,SYSINFOTABLE.YKMON,CFGSYSUSER.ALLOWOPER,CFGSYSUSER.ALLOWMON;")
            + SymbolCatalog::tr("仅形状与绑定；执行不在图符目录")));
    list.append(makeCatalogSymbol(
        kGraSetpoint,
        SymbolCatalog::tr("遥调"),
        0,
        kGrpFourRemote,
        QString::fromLatin1(
            "绑:RTCONTROL.SETTINGVALUE,RTCONTROL.CTRLSIGNALID,ARPSET.YSSIGNALID,"
            "SYSINFOTABLE.YTMON,SYSINFOTABLE.YSMON;"
            "权限:SYSINFOTABLE.YTOPERCHECK,SYSINFOTABLE.YSOPERCHECK;")
            + SymbolCatalog::tr("设定值或升降")));

    return list;
}

QList<SYMBOLFILEINFO> SymbolCatalog::builtinStationPrimarySymbols()
{
    QList<SYMBOLFILEINFO> list;

    list.append(makeSymbol(
        1501,
        stdEquipTypeById(kEquipTransformer2),
        kGrpPrimary,
        SymbolCatalog::tr("两卷，绕组数为 2，矢量与三卷分开")));
    list.append(makeSymbol(
        1502,
        stdEquipTypeById(kEquipTransformer3),
        kGrpPrimary,
        SymbolCatalog::tr("三卷，绕组数为 3，矢量与两卷分开")));
    list.append(makeSymbol(
        1503,
        stdEquipTypeById(kEquipStationTransformer),
        kGrpPrimary,
        SymbolCatalog::tr("站用变，绕组数为 2")));
    list.append(makeSymbol(
        1504,
        stdEquipTypeById(kEquipGroundingTransformer),
        kGrpPrimary,
        SymbolCatalog::tr("接地变，绕组数为 2")));
    list.append(makeSymbol(
        1505,
        stdEquipTypeById(kEquipOltcTransformer),
        kGrpPrimary,
        SymbolCatalog::tr("有载调压外观，绕组数为 2")));
    list.append(makeSymbol(
        1506,
        stdEquipTypeById(kEquipCapacitor),
        kGrpPrimary,
        SymbolCatalog::tr("电容器")));
    list.append(makeSymbol(
        1507,
        stdEquipTypeById(kEquipArrester),
        kGrpPrimary,
        SymbolCatalog::tr("避雷器")));
    list.append(makeSymbol(
        1508,
        stdEquipTypeById(kEquipDcPanel),
        kGrpPrimary,
        SymbolCatalog::tr("直流屏")));
    list.append(makeSymbol(
        1509,
        stdEquipTypeById(kEquipFeeder),
        kGrpPrimary,
        SymbolCatalog::tr("馈线")));
    list.append(makeSymbol(
        1510,
        stdEquipTypeById(kEquipBayDoor),
        kGrpPrimary,
        QString::fromLatin1("POLID=4;绑可选:RTDIGITAL.YXSIGNALID;")
            + SymbolCatalog::tr("间隔网门或柜门，开或闭")));
    list.append(makeSymbol(
        1511,
        stdEquipTypeById(kEquipGroundWire),
        kGrpPrimary,
        SymbolCatalog::tr("地线，与接地刀分开")));
    list.append(makeSymbol(
        kEquipCurrentTransformer,
        stdEquipTypeById(kEquipCurrentTransformer),
        kGrpPrimary,
        SymbolCatalog::tr("一次设备")));
    list.append(makeSymbol(
        kEquipVoltageTransformer,
        stdEquipTypeById(kEquipVoltageTransformer),
        kGrpPrimary,
        SymbolCatalog::tr("一次设备")));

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
        kEquipCurrentTransformer,
        SymbolCatalog::tr("电流互感器"),
        schemaPrimaryTag(),
        QString::fromLatin1("CT")));
    list.append(makeStdEquipType(
        kEquipVoltageTransformer,
        SymbolCatalog::tr("电压互感器"),
        schemaPrimaryTag(),
        QString::fromLatin1("VT")));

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

    list.append(makeStdEquipType(
        kEquipTransformer2,
        SymbolCatalog::tr("两卷变压器"),
        schemaPrimaryTag(),
        QString::fromLatin1("2W")));
    list.append(makeStdEquipType(
        kEquipTransformer3,
        SymbolCatalog::tr("三卷变压器"),
        schemaPrimaryTag(),
        QString::fromLatin1("3W")));
    list.append(makeStdEquipType(
        kEquipStationTransformer,
        SymbolCatalog::tr("站用变"),
        schemaStationTag(),
        QString::fromLatin1("SST")));
    list.append(makeStdEquipType(
        kEquipGroundingTransformer,
        SymbolCatalog::tr("接地变"),
        schemaPrimaryTag(),
        QString::fromLatin1("GTR")));
    list.append(makeStdEquipType(
        kEquipOltcTransformer,
        SymbolCatalog::tr("有载调压"),
        schemaPrimaryTag(),
        QString::fromLatin1("OLTC")));
    list.append(makeStdEquipType(
        kEquipCapacitor,
        SymbolCatalog::tr("电容器"),
        schemaPrimaryTag(),
        QString::fromLatin1("CAP")));
    list.append(makeStdEquipType(
        kEquipArrester,
        SymbolCatalog::tr("避雷器"),
        schemaPrimaryTag(),
        QString::fromLatin1("LA")));
    list.append(makeStdEquipType(
        kEquipDcPanel,
        SymbolCatalog::tr("直流屏"),
        schemaStationTag(),
        QString::fromLatin1("DC")));
    list.append(makeStdEquipType(
        kEquipFeeder,
        SymbolCatalog::tr("馈线"),
        schemaStationTag(),
        QString::fromLatin1("FDR")));
    list.append(makeStdEquipType(
        kEquipBayDoor,
        SymbolCatalog::tr("网门"),
        schemaPrimaryTag(),
        QString::fromLatin1("GATE")));
    list.append(makeStdEquipType(
        kEquipGroundWire,
        SymbolCatalog::tr("地线"),
        schemaPrimaryTag(),
        QString::fromLatin1("GNDW")));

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
        QString fileRemark = SymbolCatalog::tr("STDEQUIPTYPE.EQUIPTYPEID=%1")
            .arg(t.EQUIPTYPEID);
        if (t.EQUIPTYPEID == kEquipGround) {
            fileRemark = SymbolCatalog::tr("接地刀；地线为单独目录项");
        }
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

    list.append(builtinCurveStatSymbols());
    list.append(builtinSecondarySymbols());
    list.append(builtinRunStatusSymbols());
    list.append(builtinFourRemoteSymbols());
    list.append(builtinStationPrimarySymbols());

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
    if (isCurveStatGraType(equipType) || equipType == 0) {
        return empty;
    }
    const QList<SYMBOLFILEINFO> all = builtinSymbolFiles();
    for (int i = 0; i < all.size(); ++i) {
        if (all.at(i).GRATYPE == equipType) {
            return all.at(i);
        }
    }
    return empty;
}

SYMBOLFILEINFO SymbolCatalog::symbolByGraType(qint64 graType)
{
    SYMBOLFILEINFO empty;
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
