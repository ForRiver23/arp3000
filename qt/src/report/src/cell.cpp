#include "arp/report/cell.h"

#include "arp/calc/excel_translator.h"

#include <QObject>

#include <cmath>

namespace arp {
namespace report {

QString Cell::colLetter(int colIndex)
{
    QString result;
    int value = colIndex;
    do {
        result.prepend(QChar(static_cast<ushort>('A' + (value % 26))));
        value = value / 26 - 1;
    } while (value >= 0);
    return result;
}

bool Cell::parseCellRef(const QString &ref, int *rowOut, int *colOut)
{
    /* 引用的写法以计算引擎的公式翻译为准，两边认的引用一致。 */
    return calc::ExcelTranslator::parseCellRef(ref, rowOut, colOut);
}

QString reportTypeTitle(int reportType)
{
    // 原报表工具新建时的「日报(时刻)」：15 分钟一行的日报，存成日报 17。
    if (reportType == kReportTypeDailyLegacy20) {
        return QObject::tr("日报(时刻)");
    }
    switch (normalizeReportType(reportType)) {
    case kReportTypeMonthly:
        return QObject::tr("月报");
    case kReportTypeYearly:
        return QObject::tr("年报");
    case kReportTypeBreakLimit:
        return QObject::tr("越限报表");
    case kReportTypeSoe:
        return QObject::tr("SOE 报表");
    case kReportTypeRlySoe:
        return QObject::tr("保护事件报表");
    case kReportTypeSelfCheck:
        return QObject::tr("自检报表");
    case kReportTypeOperation:
        return QObject::tr("操作记录报表");
    case kReportTypeEquipCheck:
        return QObject::tr("设备检定报表");
    case kReportTypeRlySetting:
        return QObject::tr("保护定值报表");
    case kReportTypeCos:
        return QObject::tr("变位报表");
    case kReportTypeSysError:
        return QObject::tr("系统异常报表");
    case kReportTypeVqc:
        return QObject::tr("VQC 报表");
    default:
        return QObject::tr("日报");
    }
}

QString valueTypeTitle(int valueType)
{
    switch (valueType) {
    case kValueTypeMax:
        return QObject::tr("最大");
    case kValueTypeMin:
        return QObject::tr("最小");
    case kValueTypeAvg:
        return QObject::tr("平均");
    case kValueTypeSum:
        return QObject::tr("累计");
    case kValueTypeCurvePoint:
        return QObject::tr("曲线点");
    case kValueTypeRealtime:
        return QObject::tr("时刻值");
    default:
        return QObject::tr("取值类型 %1").arg(valueType);
    }
}

QString statTypeTitle(int statType)
{
    switch (statType) {
    case kStatDayAnalogHour: return QObject::tr("整点值");
    case kStatDayAnalogMax: return QObject::tr("最大值");
    case kStatDayAnalogMin: return QObject::tr("最小值");
    case kStatDayAnalogMaxTime: return QObject::tr("最大值发生时刻");
    case kStatDayAnalogMinTime: return QObject::tr("最小值发生时刻");
    case kStatDayAnalogAvg: return QObject::tr("平均值");
    case kStatDayAnalogOkRatio: return QObject::tr("合格率");
    case kStatDayAnalogUpRatio: return QObject::tr("越上限率");
    case kStatDayAnalogLowRatio: return QObject::tr("越下限率");
    case kStatDayAnalog15Min: return QObject::tr("15分钟值");
    case kStatMonthAnalogDayMax: return QObject::tr("日最大值");
    case kStatMonthAnalogDayMin: return QObject::tr("日最小值");
    case kStatMonthAnalogDayMaxTime: return QObject::tr("日最大值发生时刻");
    case kStatMonthAnalogDayMinTime: return QObject::tr("日最小值发生时刻");
    case kStatMonthAnalogDayAvg: return QObject::tr("日平均值");
    case kStatMonthAnalogMax: return QObject::tr("月最大值");
    case kStatMonthAnalogMin: return QObject::tr("月最小值");
    case kStatMonthAnalogMaxTime: return QObject::tr("月最大值时刻");
    case kStatMonthAnalogMinTime: return QObject::tr("月最小值时刻");
    case kStatMonthAnalogAvg: return QObject::tr("月平均值");
    case kStatMonthAnalogOkRatio: return QObject::tr("月合格率");
    case kStatMonthAnalogUpRatio: return QObject::tr("月越上限率");
    case kStatMonthAnalogLowRatio: return QObject::tr("月越下限率");
    case kStatYearAnalogMonthMax: return QObject::tr("月最大值");
    case kStatYearAnalogMonthMin: return QObject::tr("月最小值");
    case kStatYearAnalogMonthMaxTime: return QObject::tr("月最大值时刻");
    case kStatYearAnalogMonthMinTime: return QObject::tr("月最小值时刻");
    case kStatYearAnalogMonthAvg: return QObject::tr("月平均值");
    case kStatYearAnalogMax: return QObject::tr("年最大值");
    case kStatYearAnalogMaxTime: return QObject::tr("年最大值时刻");
    case kStatYearAnalogMin: return QObject::tr("年最小值");
    case kStatYearAnalogMinTime: return QObject::tr("年最小值时刻");
    case kStatYearAnalogAvg: return QObject::tr("年平均值");
    case kStatYearAnalogOkRatio: return QObject::tr("年合格率");
    case kStatYearAnalogUpRatio: return QObject::tr("年越上限率");
    case kStatYearAnalogLowRatio: return QObject::tr("年越下限率");
    case kStatDayPowerHourMeter: return QObject::tr("电度量整点表计数");
    case kStatDayPowerHourEnergy: return QObject::tr("整点时段电度量");
    case kStatDayPowerMaxHourEnergy: return QObject::tr("最大整点时段电度量");
    case kStatDayPowerMinHourEnergy: return QObject::tr("最小整点时段电度量");
    case kStatDayPowerMaxHourTime: return QObject::tr("最大整点时段");
    case kStatDayPowerMinHourTime: return QObject::tr("最小整点时段");
    case kStatDayPowerAvgHourEnergy: return QObject::tr("平均整点时段电度量");
    case kStatDayPowerSum: return QObject::tr("累计电度量");
    case kStatDayPower15MinMeter: return QObject::tr("电度量15分钟表计数");
    case kStatDayPowerValley: return QObject::tr("谷时段电度量");
    case kStatDayPowerFlat: return QObject::tr("平时段电度量");
    case kStatDayPowerMinuteMeter: return QObject::tr("分钟电度量表计数");
    case kStatMonthPowerDayMaxHour: return QObject::tr("日最大整点时段电度量");
    case kStatMonthPowerDayMinHour: return QObject::tr("日最小整点时段电度量");
    case kStatMonthPowerDayMaxHourTime: return QObject::tr("日最大整点时段");
    case kStatMonthPowerDayMinHourTime: return QObject::tr("日最小整点时段");
    case kStatMonthPowerDayAvgHour: return QObject::tr("日平均整点时段电度量");
    case kStatMonthPowerDaySum: return QObject::tr("日累计电度量");
    case kStatMonthPowerMaxDay: return QObject::tr("最大日电度量");
    case kStatMonthPowerMinDay: return QObject::tr("最小日电度量");
    case kStatMonthPowerMaxDayDate: return QObject::tr("最大日电度日期");
    case kStatMonthPowerMinDayDate: return QObject::tr("最小日电度日期");
    case kStatMonthPowerAvgDay: return QObject::tr("平均日电度量");
    case kStatMonthPowerSum: return QObject::tr("月累计电度量");
    case kStatMonthPowerDayMeter: return QObject::tr("电度量日整点表计数");
    case kStatYearPowerMonthSum: return QObject::tr("月累计电度量");
    case kStatYearPowerMaxMonth: return QObject::tr("最大月电度量");
    case kStatYearPowerMinMonth: return QObject::tr("最小月电度量");
    case kStatYearPowerMaxMonthDate: return QObject::tr("最大月电度月");
    case kStatYearPowerMinMonthDate: return QObject::tr("最小月电度月");
    case kStatYearPowerAvgMonth: return QObject::tr("平均月电度量");
    case kStatYearPowerSum: return QObject::tr("年累计电度量");
    default: return QObject::tr("统计码 %1").arg(statType);
    }
}

QList<int> statTypesFor(int reportType, int sigType)
{
    const int period = normalizeReportType(reportType);
    const bool isPower = sigType == kSigTypePower;
    QList<int> list;
    if (!isPower) {
        if (period == kReportTypeDaily) {
            list << kStatDayAnalogHour << kStatDayAnalogMax << kStatDayAnalogMin
                 << kStatDayAnalogMaxTime << kStatDayAnalogMinTime << kStatDayAnalogAvg
                 << kStatDayAnalogOkRatio << kStatDayAnalogUpRatio << kStatDayAnalogLowRatio
                 << kStatDayAnalog15Min;
        } else if (period == kReportTypeMonthly) {
            list << kStatMonthAnalogDayMax << kStatMonthAnalogDayMin
                 << kStatMonthAnalogDayMaxTime << kStatMonthAnalogDayMinTime
                 << kStatMonthAnalogDayAvg << kStatMonthAnalogMax << kStatMonthAnalogMin
                 << kStatMonthAnalogMaxTime << kStatMonthAnalogMinTime << kStatMonthAnalogAvg
                 << kStatMonthAnalogOkRatio << kStatMonthAnalogUpRatio << kStatMonthAnalogLowRatio;
        } else {
            list << kStatYearAnalogMonthMax << kStatYearAnalogMonthMin
                 << kStatYearAnalogMonthMaxTime << kStatYearAnalogMonthMinTime
                 << kStatYearAnalogMonthAvg << kStatYearAnalogMax << kStatYearAnalogMaxTime
                 << kStatYearAnalogMin << kStatYearAnalogMinTime << kStatYearAnalogAvg
                 << kStatYearAnalogOkRatio << kStatYearAnalogUpRatio << kStatYearAnalogLowRatio;
        }
        return list;
    }
    if (period == kReportTypeDaily) {
        list << kStatDayPowerHourMeter << kStatDayPowerHourEnergy << kStatDayPowerMaxHourEnergy
             << kStatDayPowerMinHourEnergy << kStatDayPowerMaxHourTime << kStatDayPowerMinHourTime
             << kStatDayPowerAvgHourEnergy << kStatDayPowerSum << kStatDayPower15MinMeter
             << kStatDayPowerMinuteMeter;
    } else if (period == kReportTypeMonthly) {
        list << kStatMonthPowerDayMaxHour << kStatMonthPowerDayMinHour
             << kStatMonthPowerDayMaxHourTime << kStatMonthPowerDayMinHourTime
             << kStatMonthPowerDayAvgHour << kStatMonthPowerDaySum << kStatMonthPowerDayMeter
             << kStatMonthPowerMaxDay << kStatMonthPowerMinDay << kStatMonthPowerMaxDayDate
             << kStatMonthPowerMinDayDate << kStatMonthPowerAvgDay << kStatMonthPowerSum;
    } else {
        list << kStatYearPowerMonthSum << kStatYearPowerMaxMonth << kStatYearPowerMinMonth
             << kStatYearPowerMaxMonthDate << kStatYearPowerMinMonthDate
             << kStatYearPowerAvgMonth << kStatYearPowerSum;
    }
    return list;
}

bool statTypeNeedsOffset(int statType)
{
    switch (statType) {
    case kStatDayAnalogHour:
    case kStatDayAnalog15Min:
    case kStatMonthAnalogDayMax:
    case kStatMonthAnalogDayMin:
    case kStatMonthAnalogDayMaxTime:
    case kStatMonthAnalogDayMinTime:
    case kStatMonthAnalogDayAvg:
    case kStatYearAnalogMonthMax:
    case kStatYearAnalogMonthMin:
    case kStatYearAnalogMonthMaxTime:
    case kStatYearAnalogMonthMinTime:
    case kStatYearAnalogMonthAvg:
    case kStatDayPowerHourMeter:
    case kStatDayPowerHourEnergy:
    case kStatDayPower15MinMeter:
    case kStatDayPowerMinuteMeter:
    case kStatMonthPowerDayMaxHour:
    case kStatMonthPowerDayMinHour:
    case kStatMonthPowerDayMaxHourTime:
    case kStatMonthPowerDayMinHourTime:
    case kStatMonthPowerDayAvgHour:
    case kStatMonthPowerDaySum:
    case kStatMonthPowerDayMeter:
    case kStatYearPowerMonthSum:
        return true;
    default:
        return false;
    }
}

bool statTypeIs15Min(int statType)
{
    return statType == kStatDayAnalog15Min || statType == kStatDayPower15MinMeter;
}

bool statTypeUsesMinutesOffset(int statType)
{
    return statTypeIs15Min(statType) || statType == kStatDayPowerMinuteMeter;
}

bool statTypeIsTimestamp(int statType)
{
    switch (statType) {
    case kStatDayAnalogMaxTime:
    case kStatDayAnalogMinTime:
    case kStatMonthAnalogDayMaxTime:
    case kStatMonthAnalogDayMinTime:
    case kStatMonthAnalogMaxTime:
    case kStatMonthAnalogMinTime:
    case kStatYearAnalogMonthMaxTime:
    case kStatYearAnalogMonthMinTime:
    case kStatYearAnalogMaxTime:
    case kStatYearAnalogMinTime:
    case kStatDayPowerMaxHourTime:
    case kStatDayPowerMinHourTime:
    case kStatMonthPowerDayMaxHourTime:
    case kStatMonthPowerDayMinHourTime:
    case kStatMonthPowerMaxDayDate:
    case kStatMonthPowerMinDayDate:
    case kStatYearPowerMaxMonthDate:
    case kStatYearPowerMinMonthDate:
        return true;
    default:
        return false;
    }
}

bool statTypeUsesUpLow(int statType)
{
    switch (statType) {
    case kStatDayAnalogOkRatio:
    case kStatDayAnalogUpRatio:
    case kStatDayAnalogLowRatio:
    case kStatMonthAnalogOkRatio:
    case kStatMonthAnalogUpRatio:
    case kStatMonthAnalogLowRatio:
    case kStatYearAnalogOkRatio:
    case kStatYearAnalogUpRatio:
    case kStatYearAnalogLowRatio:
        return true;
    default:
        return false;
    }
}

int legacyValueTypeFromStat(int statType)
{
    switch (statType) {
    case kStatDayAnalogMax:
    case kStatDayAnalogMaxTime:
    case kStatMonthAnalogDayMax:
    case kStatMonthAnalogDayMaxTime:
    case kStatMonthAnalogMax:
    case kStatMonthAnalogMaxTime:
    case kStatYearAnalogMonthMax:
    case kStatYearAnalogMonthMaxTime:
    case kStatYearAnalogMax:
    case kStatYearAnalogMaxTime:
    case kStatDayPowerMaxHourEnergy:
    case kStatDayPowerMaxHourTime:
    case kStatMonthPowerDayMaxHour:
    case kStatMonthPowerDayMaxHourTime:
    case kStatMonthPowerMaxDay:
    case kStatMonthPowerMaxDayDate:
    case kStatYearPowerMaxMonth:
    case kStatYearPowerMaxMonthDate:
        return kValueTypeMax;
    case kStatDayAnalogMin:
    case kStatDayAnalogMinTime:
    case kStatMonthAnalogDayMin:
    case kStatMonthAnalogDayMinTime:
    case kStatMonthAnalogMin:
    case kStatMonthAnalogMinTime:
    case kStatYearAnalogMonthMin:
    case kStatYearAnalogMonthMinTime:
    case kStatYearAnalogMin:
    case kStatYearAnalogMinTime:
    case kStatDayPowerMinHourEnergy:
    case kStatDayPowerMinHourTime:
    case kStatMonthPowerDayMinHour:
    case kStatMonthPowerDayMinHourTime:
    case kStatMonthPowerMinDay:
    case kStatMonthPowerMinDayDate:
    case kStatYearPowerMinMonth:
    case kStatYearPowerMinMonthDate:
        return kValueTypeMin;
    case kStatDayAnalogAvg:
    case kStatMonthAnalogDayAvg:
    case kStatMonthAnalogAvg:
    case kStatYearAnalogMonthAvg:
    case kStatYearAnalogAvg:
    case kStatDayPowerAvgHourEnergy:
    case kStatMonthPowerDayAvgHour:
    case kStatMonthPowerAvgDay:
    case kStatYearPowerAvgMonth:
    case kStatDayAnalogOkRatio:
    case kStatDayAnalogUpRatio:
    case kStatDayAnalogLowRatio:
    case kStatMonthAnalogOkRatio:
    case kStatMonthAnalogUpRatio:
    case kStatMonthAnalogLowRatio:
    case kStatYearAnalogOkRatio:
    case kStatYearAnalogUpRatio:
    case kStatYearAnalogLowRatio:
        return kValueTypeAvg;
    case kStatDayPowerHourEnergy:
    case kStatDayPowerSum:
    case kStatMonthPowerDaySum:
    case kStatMonthPowerSum:
    case kStatYearPowerMonthSum:
    case kStatYearPowerSum:
        return kValueTypeSum;
    case kStatDayAnalog15Min:
    case kStatDayPower15MinMeter:
    case kStatDayPowerMinuteMeter:
        return kValueTypeCurvePoint;
    default:
        return kValueTypeRealtime;
    }
}

int statTypeFromLegacy(int reportType, int sigType, int valueType, bool hasTimeSlot)
{
    const int period = normalizeReportType(reportType);
    const bool isPower = sigType == kSigTypePower;
    if (!isPower) {
        if (period == kReportTypeDaily) {
            if (valueType == kValueTypeMax) return kStatDayAnalogMax;
            if (valueType == kValueTypeMin) return kStatDayAnalogMin;
            if (valueType == kValueTypeAvg) return kStatDayAnalogAvg;
            return kStatDayAnalogHour;
        }
        if (period == kReportTypeMonthly) {
            if (hasTimeSlot) {
                if (valueType == kValueTypeMin) return kStatMonthAnalogDayMin;
                if (valueType == kValueTypeAvg) return kStatMonthAnalogDayAvg;
                return kStatMonthAnalogDayMax;
            }
            if (valueType == kValueTypeMin) return kStatMonthAnalogMin;
            if (valueType == kValueTypeAvg) return kStatMonthAnalogAvg;
            return kStatMonthAnalogMax;
        }
        if (hasTimeSlot) {
            if (valueType == kValueTypeMin) return kStatYearAnalogMonthMin;
            if (valueType == kValueTypeAvg) return kStatYearAnalogMonthAvg;
            return kStatYearAnalogMonthMax;
        }
        if (valueType == kValueTypeMin) return kStatYearAnalogMin;
        if (valueType == kValueTypeAvg) return kStatYearAnalogAvg;
        return kStatYearAnalogMax;
    }
    if (period == kReportTypeDaily) {
        if (valueType == kValueTypeSum) return hasTimeSlot ? kStatDayPowerHourEnergy : kStatDayPowerSum;
        if (valueType == kValueTypeMax) return kStatDayPowerMaxHourEnergy;
        if (valueType == kValueTypeMin) return kStatDayPowerMinHourEnergy;
        if (valueType == kValueTypeAvg) return kStatDayPowerAvgHourEnergy;
        return kStatDayPowerHourMeter;
    }
    if (period == kReportTypeMonthly) {
        if (hasTimeSlot) {
            if (valueType == kValueTypeSum) return kStatMonthPowerDaySum;
            if (valueType == kValueTypeMax) return kStatMonthPowerDayMaxHour;
            if (valueType == kValueTypeMin) return kStatMonthPowerDayMinHour;
            if (valueType == kValueTypeAvg) return kStatMonthPowerDayAvgHour;
            return kStatMonthPowerDayMeter;
        }
        if (valueType == kValueTypeMax) return kStatMonthPowerMaxDay;
        if (valueType == kValueTypeMin) return kStatMonthPowerMinDay;
        if (valueType == kValueTypeAvg) return kStatMonthPowerAvgDay;
        return kStatMonthPowerSum;
    }
    if (hasTimeSlot) {
        return kStatYearPowerMonthSum;
    }
    if (valueType == kValueTypeMax) return kStatYearPowerMaxMonth;
    if (valueType == kValueTypeMin) return kStatYearPowerMinMonth;
    if (valueType == kValueTypeAvg) return kStatYearPowerAvgMonth;
    return kStatYearPowerSum;
}

QString signalCellLabel(const Cell &cell)
{
    const QString name = cell.signalName.isEmpty() ? QObject::tr("登记 %1").arg(cell.linkId)
                                                   : cell.signalName;
    const QString kind = isStatCellType(cell.statType) ? statTypeTitle(cell.statType)
                                                       : valueTypeTitle(cell.valueType);
    return QObject::tr("%1·%2").arg(name, kind);
}

double roundReportNumber(double value, int digits)
{
    if (!std::isfinite(value)) {
        return value;
    }
    const double factor = std::pow(10.0, static_cast<double>(digits));
    const double scaled = QString::number(std::fabs(value) * factor, 'g', 15).toDouble();
    const double rounded = std::floor(scaled + 0.5) / factor;
    return value < 0.0 ? -rounded : rounded;
}

namespace {

QString expandScientificFixed(const QString &sci)
{
    const int ePos = sci.indexOf(QLatin1Char('e'), 0, Qt::CaseInsensitive);
    if (ePos < 0) {
        return sci;
    }
    const int exp = sci.mid(ePos + 1).toInt();
    QString mantissa = sci.left(ePos);
    const int dot = mantissa.indexOf(QLatin1Char('.'));
    const int intLen = dot >= 0 ? dot : mantissa.size();
    if (dot >= 0) {
        mantissa.remove(dot, 1);
    }
    const int newDot = intLen + exp;
    if (newDot <= 0) {
        return QStringLiteral("0.") + QString(-newDot, QLatin1Char('0')) + mantissa;
    }
    if (newDot >= mantissa.size()) {
        return mantissa + QString(newDot - mantissa.size(), QLatin1Char('0'));
    }
    return mantissa.left(newDot) + QLatin1Char('.') + mantissa.mid(newDot);
}

QString truncatePositiveDecimalText(double absVal, int places)
{
    if (absVal == 0.0) {
        return places > 0 ? (QStringLiteral("0.") + QString(places, QLatin1Char('0')))
                          : QStringLiteral("0");
    }
    // 整数与目标小数位总有效数字不超过 14 位时用 15 位有效数字消除二进制浮点尾差（如 45.8 -> "45.8"），
    // 超出 14 位时直接用定点十进制展开，避免乘 10^places 溢出 Inf 或第 16 位四舍五入进位。
    const double gThreshold = std::pow(10.0, static_cast<double>(qMax(0, 14 - places)));
    QString fixed = (absVal < gThreshold)
        ? expandScientificFixed(QString::number(absVal, 'g', 15))
        : QString::number(absVal, 'f', places + 2);
    const int dot = fixed.indexOf(QLatin1Char('.'));
    if (places <= 0) {
        return dot >= 0 ? fixed.left(dot) : fixed;
    }
    if (dot < 0) {
        return fixed + QLatin1Char('.') + QString(places, QLatin1Char('0'));
    }
    const int have = fixed.size() - dot - 1;
    if (have >= places) {
        return fixed.left(dot + 1 + places);
    }
    return fixed + QString(places - have, QLatin1Char('0'));
}

} // namespace

double truncateReportNumber(double value, int digits)
{
    if (!std::isfinite(value) || value == 0.0) {
        return value;
    }
    const int places = qBound(0, digits, 15);
    const double truncated = truncatePositiveDecimalText(std::fabs(value), places).toDouble();
    return value < 0.0 ? -truncated : truncated;
}

QString formatReportNumber(double value, int decimals)
{
    if (!std::isfinite(value)) {
        return QString::number(value);
    }
    const int places = qBound(0, decimals, 10);
    const QString unsignedText = truncatePositiveDecimalText(std::fabs(value), places);
    bool allZero = true;
    for (int i = 0; i < unsignedText.size(); ++i) {
        const QChar c = unsignedText.at(i);
        if (c != QLatin1Char('0') && c != QLatin1Char('.')) {
            allZero = false;
            break;
        }
    }
    return (value < 0.0 && !allZero) ? (QLatin1Char('-') + unsignedText) : unsignedText;
}

} // namespace report
} // namespace arp
