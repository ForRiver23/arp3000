#include "arp/report/report_cell.h"

#include <QObject>

#include <cmath>

namespace arp {
namespace report {

QString ReportCell::colLetter(int colIndex)
{
    QString result;
    int value = colIndex;
    do {
        result.prepend(QChar(static_cast<ushort>('A' + (value % 26))));
        value = value / 26 - 1;
    } while (value >= 0);
    return result;
}

bool ReportCell::parseCellRef(const QString &ref, int *rowOut, int *colOut)
{
    if (rowOut == nullptr || colOut == nullptr) {
        return false;
    }
    /* 只认「字母在前、数字在后」：A1、ab12。列最多 3 个字母、行最多 7 位，防止溢出。 */
    int i = 0;
    int col = 0;
    while (i < ref.size() && ref.at(i).unicode() < 128 && ref.at(i).isLetter()) {
        col = col * 26 + (ref.at(i).toUpper().unicode() - static_cast<ushort>('A') + 1);
        ++i;
    }
    const int letters = i;
    int row = 0;
    while (i < ref.size() && ref.at(i).unicode() < 128 && ref.at(i).isDigit()) {
        row = row * 10 + (ref.at(i).unicode() - static_cast<ushort>('0'));
        ++i;
    }
    const int digits = i - letters;
    if (i != ref.size() || letters == 0 || letters > 3 || digits == 0 || digits > 7 || row == 0) {
        return false;
    }
    *colOut = col - 1;
    *rowOut = row - 1;
    return true;
}

QString reportTypeTitle(int reportType)
{
    switch (reportType) {
    case kReportTypeMonthly:
        return QObject::tr("月报");
    case kReportTypeYearly:
        return QObject::tr("年报");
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

QString formatReportNumber(double value, int decimals)
{
    const int places = qBound(0, decimals, 10);
    QString text = QString::number(roundReportNumber(value, places), 'f', places);
    /* -0.0 舍入后显示成 "-0"、"-0.00" 时去掉负号。 */
    if (text.startsWith(QLatin1Char('-')) && text.toDouble() == 0.0) {
        text.remove(0, 1);
    }
    return text;
}

} // namespace report
} // namespace arp
