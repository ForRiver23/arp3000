#ifndef ARP_REPORT_REPORT_CELL_H
#define ARP_REPORT_REPORT_CELL_H

#include "arp/report/report_constants.h"
#include "arp/report/report_schema.h"

#include <QString>

namespace arp {
namespace report {

struct ReportCell {
    int row;
    int col;
    qint64 cellId;
    int cellType;
    int sigType;
    int valueType;
    qint64 signalId;
    qint64 linkId;
    qint64 offsetTime;
    int decimalPlaces;
    QString text;
    QString formula;
    QString displayText;
    /* 运行结果的数值，不经过小数位舍入；公式引用它，不引用显示文字。 */
    double runValue;
    bool hasRunValue;
    /* 运行出错或缺数的原因，显示在属性栏，不进导出。 */
    QString runMessage;
    bool missing;
    bool hasError;

    ReportCell()
        : row(0)
        , col(0)
        , cellId(0)
        , cellType(kCellTypeText)
        , sigType(0)
        , valueType(kValueTypeRealtime)
        , signalId(0)
        , linkId(0)
        , offsetTime(0)
        , decimalPlaces(1)
        , runValue(0.0)
        , hasRunValue(false)
        , missing(false)
        , hasError(false)
    {
    }

    QString runDisplay() const
    {
        if (missing || hasError) {
            return QString::fromLatin1(kMissingDisplay);
        }
        if (!displayText.isEmpty()) {
            return displayText;
        }
        return text;
    }

    QString cellKey() const
    {
        return colLetter(col) + QString::number(row + 1);
    }

    static QString colLetter(int colIndex);
    static bool parseCellRef(const QString &ref, int *rowOut, int *colOut);
};

/*
 * 按 Excel 的 ROUND 舍入：半数远离零。先按 15 位有效数字规整，
 * 所以 2.675 保留两位得 2.68（二进制里它是 2.67499…，直接舍入会得 2.67）。
 */
double roundReportNumber(double value, int digits);

/* 运行显示的数字格式。decimals 是 CELLINFOU.XIAOSHUWEI，0 表示整数，超出 0～10 的按边界取。 */
QString formatReportNumber(double value, int decimals);

} // namespace report
} // namespace arp

#endif
