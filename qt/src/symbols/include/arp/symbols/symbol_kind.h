#ifndef ARP_SYMBOLS_SYMBOL_KIND_H
#define ARP_SYMBOLS_SYMBOL_KIND_H

#include <QtGlobal>

namespace arp {
namespace symbols {

/* 图元种类，全程序唯一的一份编号。
 * 取值就是 SYMBOLFILEINFO.GRAID；形状图元的 GRATYPE 与之同值（draw 的样例、画布的调色板都按这套编号写库）。
 * 曲线统计目录的 GRATYPE 为 301、302、303，GRAID 为 3001、3002、3003。
 * 二次与四遥目录项的 GRATYPE 为 0，只靠 GRAID 区分。
 * 不要在别处另写编号；要加种类，只在这里和 symbol_kind_info.cpp 的表里加。 */
enum SymbolKind {
    SymbolKindNone = 0,

    // 一次设备（GRPID 1），GRATYPE 与 GRAID 同值。
    SymbolKindBreaker = 1,
    SymbolKindDisconnector = 2,
    SymbolKindEarthingSwitch = 3,
    SymbolKindTransformer2 = 4,
    SymbolKindTransformer3 = 5,
    SymbolKindBusbar = 6,
    SymbolKindCurrentTransformer = 7,
    SymbolKindVoltageTransformer = 8,
    SymbolKindArrester = 9,
    SymbolKindCapacitor = 10,
    SymbolKindReactor = 11,
    SymbolKindGenerator = 12,

    // 新能源（GRPID 2）。汇流箱沿用 STDEQUIPTYPE 目录里已有的 26。
    SymbolKindPhotovoltaic = 13,
    SymbolKindWind = 14,
    SymbolKindStorage = 15,
    SymbolKindInverter = 16,
    SymbolKindSvg = 17,
    SymbolKindBoxTransformer = 18,
    // 储能变流器（交直流双向，2026-11-29）。
    SymbolKindPcs = 19,
    SymbolKindCombinerBox = 26,

    // 新能源动态元件（GRPID 2，GRATYPE 0；用户 2026-11-17「考虑储能充电 SOC 与光伏风机发电图元，考虑
    // 风向图元件与日照图元件」）：按关联的遥测画，不是一次设备，没有端子。
    SymbolKindStorageSoc = 2001,
    SymbolKindPvOutput = 2002,
    SymbolKindWindOutput = 2003,
    SymbolKindWindDirection = 2004,
    SymbolKindIrradiance = 2005,

    // 一次设备补充（GRPID 1）。
    SymbolKindDcPanel = 27,
    SymbolKindFeeder = 28,
    SymbolKindBayDoor = 29,
    SymbolKindGroundWire = 30,
    SymbolKindHandcart = 31,
    // 厂站高频补充的一次设备（GRPID 1，2026-11-29）：熔断器、负荷开关、双分裂变压器、自耦变压器、
    // 消弧线圈、接地电阻、电动机、一般负荷、阻波器、SVC、充电机、蓄电池组、柴油发电机。
    SymbolKindFuse = 32,
    SymbolKindLoadSwitch = 33,
    SymbolKindSplitTransformer = 34,
    SymbolKindAutoTransformer = 35,
    SymbolKindArcSuppressionCoil = 36,
    SymbolKindGroundingResistor = 37,
    SymbolKindMotor = 38,
    SymbolKindLoad = 39,
    SymbolKindWaveTrap = 40,
    SymbolKindSvc = 41,
    SymbolKindCharger = 42,
    SymbolKindBatteryBank = 43,
    SymbolKindDieselGenerator = 44,
    SymbolKindStationTransformer = 52,
    SymbolKindGroundingTransformer = 53,
    SymbolKindOltcTransformer = 54,

    // 横向的开关（GRPID 1，用户 2026-11-17「断路器也需要横向与纵向」）：图形是竖向的转 90°，
    // 端子在左右两端。GRATYPE 和设备类型取竖向的那个（1、2、3、31），GRAID 另编，按 GRAID 区分横竖。
    SymbolKindBreakerHorizontal = 101,
    SymbolKindDisconnectorHorizontal = 102,
    SymbolKindEarthingSwitchHorizontal = 103,
    SymbolKindHandcartHorizontal = 104,
    SymbolKindLoadSwitchHorizontal = 105,

    // 曲线统计（GRPID 3）。GRAID 3001 到 3003，GRATYPE 301 到 303。
    SymbolKindRealtimeCurve = 3001,
    SymbolKindHistCurve = 3002,
    SymbolKindStatChart = 3003,

    // 二次（GRPID 4）。
    SymbolKindAnnunciatorPanel = 4001,
    SymbolKindSignalLamp = 4002,
    SymbolKindSoftStrap = 4003,
    SymbolKindHardStrap = 4004,

    // 运行状态目录（GRPID 5）与四遥显示目录（GRPID 6）。GRATYPE 为 0。
    // 远方就地画成方形面板上的旋钮、网络（通讯）状态画成网口、五防画成锁、投入退出画成压板、时间画成数码管
    // （用户 2026-11-17）。远方就地、网络状态与四遥显示是标注型图元（SymbolRenderer::isCatalogMark）。
    SymbolKindRemoteLocal = 5001,
    SymbolKindNetStatus = 5002,
    SymbolKindInterlock = 5003,
    SymbolKindInOut = 5004,
    SymbolKindClock = 5005,
    // A/B 双网元件（用户 2026-11-17 给的截图）：深蓝圆角面板上的设备图标、名称、型号、通讯状态和
    // A网、B网两个网口。装置、交换机、计算机三种，只是图标不同。
    SymbolKindDualNetDevice = 5006,
    SymbolKindDualNetSwitch = 5007,
    SymbolKindDualNetComputer = 5008,
    SymbolKindAnalogDisplay = 6001,
    SymbolKindRemoteControl = 6002,
    SymbolKindSetpoint = 6003,
    // 信号表格（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示」）：遥测表格 6004、
    // 遥信表格 6005，表格类型按 GRAID 定。列、行数和各行关联的信号存在画面内容里（canvas 的 table_style.h）。
    SymbolKindTelemetryTable = 6004,
    SymbolKindDigitalTable = 6005,
    // 四遥显示的动态监视元件（2026-11-29）：按关联的遥测画（同新能源动态元件，SymbolRenderer::isGauge），
    // 潮流方向、圆形表盘、模拟量棒图、主变档位。没有端子。
    SymbolKindPowerFlow = 6006,
    SymbolKindDialGauge = 6007,
    SymbolKindBarGauge = 6008,
    SymbolKindTapChanger = 6009
};

// 符号组标识，即 SYMBOLGRPINFO.GRPID。
const qint64 kGrpPrimary = 1;
const qint64 kGrpNewEnergy = 2;
const qint64 kGrpCurveStat = 3;
const qint64 kGrpSecondary = 4;
const qint64 kGrpRunStatus = 5;
const qint64 kGrpFourRemote = 6;

// 图元状态，只用于绘制，不入库。
// 分、合、不定是遥信位置态（双位遥信 00、11 为不定）；检修、通讯中断是挂牌和链路状态。
// 不定态画黄色的一帧，闪烁由调用方的时钟控制。
enum class SymbolState {
    Normal,
    Open,
    Closed,
    Indeterminate,
    Maintenance,
    CommBreak
};

} // namespace symbols
} // namespace arp

#endif
