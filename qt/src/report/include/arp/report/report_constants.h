#ifndef ARP_REPORT_REPORT_CONSTANTS_H
#define ARP_REPORT_REPORT_CONSTANTS_H

namespace arp {
namespace report {

/*
 * REPORTINFOU.REPORTTYPE — 沿用 NS3000-S 高低半字节位域编码：
 *   type & 0xF0 == 0x10 (16)：常规周期报表（17 日报、18 月报、19 年报）
 *   type & 0xF0 == 0x40 (64)：事件 / 专项报表（规则存 RULEINFOU）
 * 兼容旧版 arp3000 已入库的 1/2/3 编码（读出时 normalizeReportType 归一到 17/18/19）。
 */
const int kReportTypeGroupMask = 0xF0;
const int kReportTypeGroupNormal = 16;   // 0x10
const int kReportTypeGroupSpecial = 64;  // 0x40

const int kReportTypeDaily = 17;         // 0x11 日报
const int kReportTypeMonthly = 18;       // 0x12 月报
const int kReportTypeYearly = 19;        // 0x13 年报
const int kReportTypeDailyLegacy20 = 20; // 原系统兼容码，归一为日报 17

const int kLegacyReportTypeDaily = 1;
const int kLegacyReportTypeMonthly = 2;
const int kLegacyReportTypeYearly = 3;

/* 事件 / 专项报表类型（规则存 RULEINFOU，本轮仅保留编码与表结构）。 */
const int kReportTypeBreakLimit = 65;    // 越限报表
const int kReportTypeSoe = 66;           // SOE 报表
const int kReportTypeRlySoe = 67;        // 保护事件报表
const int kReportTypeSelfCheck = 68;     // 自检报表
const int kReportTypeOperation = 69;     // 操作记录报表
const int kReportTypeEquipCheck = 70;    // 设备检定报表
const int kReportTypeRlySetting = 71;    // 保护定值报表
const int kReportTypeCos = 72;           // 变位报表
const int kReportTypeSysError = 73;      // 系统异常报表
const int kReportTypeVqc = 80;           // VQC 报表

inline int normalizeReportType(int raw)
{
    if (raw == kLegacyReportTypeDaily || raw == kReportTypeDailyLegacy20) {
        return kReportTypeDaily;
    }
    if (raw == kLegacyReportTypeMonthly) {
        return kReportTypeMonthly;
    }
    if (raw == kLegacyReportTypeYearly) {
        return kReportTypeYearly;
    }
    if (raw == kReportTypeDaily || raw == kReportTypeMonthly || raw == kReportTypeYearly) {
        return raw;
    }
    if ((raw & kReportTypeGroupMask) == kReportTypeGroupSpecial) {
        return raw;
    }
    return kReportTypeDaily;
}

inline bool isEventReportType(int reportType)
{
    return (reportType & kReportTypeGroupMask) == kReportTypeGroupSpecial;
}

/* 内存与旧版 CELLINFOU.CELLTYPE 分类 */
const int kCellTypeText = 0;
const int kCellTypeFormula = 1;
const int kCellTypeSignal = 2;
const int kCellTypeTimeLabel = 3;
const int kCellTypeStaticNumber = 4;

/*
 * NS3000-S CELLINFOU.CELLTYPE 16 位位域统计码：(信号类 << 12) | (周期 << 8) | 子类型
 *   信号类：0x1000 遥测（Analog），0x2000 电度 / 遥脉（Power）
 *   周期：  0x0100 日报，0x0200 月报，0x0300 年报
 */
const int kStatClassMask = 0xF000;
const int kStatClassAnalog = 0x1000;
const int kStatClassPower = 0x2000;
const int kStatPeriodMask = 0x0F00;
const int kStatPeriodDay = 0x0100;
const int kStatPeriodMonth = 0x0200;
const int kStatPeriodYear = 0x0300;

/* 日报遥测（0x1100 = 4352..4361） */
const int kStatDayAnalogHour = 4352;       // 整点值
const int kStatDayAnalogMax = 4353;        // 最大值
const int kStatDayAnalogMin = 4354;        // 最小值
const int kStatDayAnalogMaxTime = 4355;    // 最大值发生时刻 (HH:mm:ss)
const int kStatDayAnalogMinTime = 4356;    // 最小值发生时刻 (HH:mm:ss)
const int kStatDayAnalogAvg = 4357;        // 平均值
const int kStatDayAnalogOkRatio = 4358;    // 合格率 (LOW <= v <= UP)
const int kStatDayAnalogUpRatio = 4359;    // 越上限率 (v > UP)
const int kStatDayAnalogLowRatio = 4360;   // 越下限率 (v < LOW)
const int kStatDayAnalog15Min = 4361;      // 15 分钟值 (OFFSETTIME 为分钟偏移)

/* 月报遥测（0x1200 = 4608..4620） */
const int kStatMonthAnalogDayMax = 4608;      // 日最大值
const int kStatMonthAnalogDayMin = 4609;      // 日最小值
const int kStatMonthAnalogDayMaxTime = 4610;  // 日最大值发生时刻 (HH:mm:ss)
const int kStatMonthAnalogDayMinTime = 4611;  // 日最小值发生时刻 (HH:mm:ss)
const int kStatMonthAnalogDayAvg = 4612;      // 日平均值
const int kStatMonthAnalogMax = 4613;         // 月最大值
const int kStatMonthAnalogMin = 4614;         // 月最小值
const int kStatMonthAnalogMaxTime = 4615;     // 月最大值时刻 (yyyy-MM-dd HH:mm:ss)
const int kStatMonthAnalogMinTime = 4616;     // 月最小值时刻 (yyyy-MM-dd HH:mm:ss)
const int kStatMonthAnalogAvg = 4617;         // 月平均值
const int kStatMonthAnalogOkRatio = 4618;     // 月合格率
const int kStatMonthAnalogUpRatio = 4619;     // 月越上限率
const int kStatMonthAnalogLowRatio = 4620;    // 月越下限率

/* 年报遥测（0x1300 = 4864..4876，注意 4870 是年最大值时刻、4871 是年最小值） */
const int kStatYearAnalogMonthMax = 4864;      // 月最大值
const int kStatYearAnalogMonthMin = 4865;      // 月最小值
const int kStatYearAnalogMonthMaxTime = 4866;  // 月最大值时刻 (MM-dd HH:mm:ss)
const int kStatYearAnalogMonthMinTime = 4867;  // 月最小值时刻 (MM-dd HH:mm:ss)
const int kStatYearAnalogMonthAvg = 4868;      // 月平均值
const int kStatYearAnalogMax = 4869;           // 年最大值
const int kStatYearAnalogMaxTime = 4870;       // 年最大值时刻 (yyyy-MM-dd HH:mm:ss)
const int kStatYearAnalogMin = 4871;           // 年最小值
const int kStatYearAnalogMinTime = 4872;       // 年最小值时刻 (yyyy-MM-dd HH:mm:ss)
const int kStatYearAnalogAvg = 4873;           // 年平均值
const int kStatYearAnalogOkRatio = 4874;       // 年合格率
const int kStatYearAnalogUpRatio = 4875;       // 年越上限率
const int kStatYearAnalogLowRatio = 4876;      // 年越下限率

/* 日报电度（0x2100 = 8448..8459） */
const int kStatDayPowerHourMeter = 8448;       // 电度量整点表计数
const int kStatDayPowerHourEnergy = 8449;      // 整点时段电度量
const int kStatDayPowerMaxHourEnergy = 8450;   // 最大整点时段电度量
const int kStatDayPowerMinHourEnergy = 8451;   // 最小整点时段电度量
const int kStatDayPowerMaxHourTime = 8452;     // 最大整点时段 (HH:mm:ss)
const int kStatDayPowerMinHourTime = 8453;     // 最小整点时段 (HH:mm:ss)
const int kStatDayPowerAvgHourEnergy = 8454;   // 平均整点时段电度量
const int kStatDayPowerSum = 8455;             // 累计电度量
const int kStatDayPower15MinMeter = 8456;      // 电度量 15 分钟表计数 (OFFSETTIME 为分钟偏移)
const int kStatDayPowerValley = 8457;          // 谷时段电度量（保留码位）
const int kStatDayPowerFlat = 8458;            // 平时段电度量（保留码位）
const int kStatDayPowerMinuteMeter = 8459;     // 分钟电度量表计数 (OFFSETTIME 为分钟偏移)

/* 月报电度（0x2200 = 8704..8716） */
const int kStatMonthPowerDayMaxHour = 8704;       // 日最大整点时段电度量
const int kStatMonthPowerDayMinHour = 8705;       // 日最小整点时段电度量
const int kStatMonthPowerDayMaxHourTime = 8706;   // 日最大整点时段 (HH:mm:ss)
const int kStatMonthPowerDayMinHourTime = 8707;   // 日最小整点时段 (HH:mm:ss)
const int kStatMonthPowerDayAvgHour = 8708;       // 日平均整点时段电度量
const int kStatMonthPowerDaySum = 8709;           // 日累计电度量
const int kStatMonthPowerMaxDay = 8710;           // 最大日电度量
const int kStatMonthPowerMinDay = 8711;           // 最小日电度量
const int kStatMonthPowerMaxDayDate = 8712;       // 最大日电度日期 (yyyy-MM-dd)
const int kStatMonthPowerMinDayDate = 8713;       // 最小日电度日期 (yyyy-MM-dd)
const int kStatMonthPowerAvgDay = 8714;           // 平均日电度量
const int kStatMonthPowerSum = 8715;              // 月累计电度量
const int kStatMonthPowerDayMeter = 8716;         // 电度量日整点表计数

/* 年报电度（0x2300 = 8960..8966） */
const int kStatYearPowerMonthSum = 8960;          // 月累计电度量
const int kStatYearPowerMaxMonth = 8961;          // 最大月电度量
const int kStatYearPowerMinMonth = 8962;          // 最小月电度量
const int kStatYearPowerMaxMonthDate = 8963;      // 最大月电度月 (yyyy-MM)
const int kStatYearPowerMinMonthDate = 8964;      // 最小月电度月 (yyyy-MM)
const int kStatYearPowerAvgMonth = 8965;          // 平均月电度量
const int kStatYearPowerSum = 8966;               // 年累计电度量

inline bool isStatCellType(int cellType)
{
    const int cls = cellType & kStatClassMask;
    return cls == kStatClassAnalog || cls == kStatClassPower;
}

/* RPTTIMECELLU.OFFSETTIME >= 100 表示日报 15 分钟格：(offset - 100) * 15 分钟 */
const int kTimeOffset15MinBase = 100;

/* 极值/均值统计口径（对应原系统 MaxMinValueMode） */
const int kStatModeFullSamples = 0;   // 按时段内全部有效采样点统计（默认）
const int kStatModeHourlyClock = 1;   // 仅按 24 个整点值统计

/* CELLINFOU.SIGTYPE — 与 HTDAYSTORE.SIGTYPE / schema 视图一致 */
const int kSigTypeAnalog = 1;
const int kSigTypeDigital = 2;
const int kSigTypePower = 3;

/* CELLINFOU.VALUETYPE — 历史统计列（兼容旧定义与辅助映射） */
const int kValueTypeRealtime = 0;
const int kValueTypeMax = 1;
const int kValueTypeMin = 2;
const int kValueTypeAvg = 3;
const int kValueTypeSum = 4;
const int kValueTypeCurvePoint = 5;

/* 时间轴方向：ROWQUERY=1 横轴，COLQUERY=1 纵轴（可同时只启用其一为主轴）。 */
const int kTimeAxisHorizontal = 1;
const int kTimeAxisVertical = 2;

const char kMissingDisplay[] = "*";
const char kPasswordEnvName[] = "ARP_DB_PASSWORD";

} // namespace report
} // namespace arp

#endif
