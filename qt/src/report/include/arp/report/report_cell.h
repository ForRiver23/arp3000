#ifndef ARP_REPORT_REPORT_CELL_H
#define ARP_REPORT_REPORT_CELL_H

#include "arp/report/report_constants.h"

#include <QString>
#include <QVariantHash>

namespace arp {
namespace report {

/*
 * 报表的一个单元格。设计内容对应 CELLINFOU 一行（时间单元格对应 RPTTIMECELLU 一行），
 * 运行结果只在内存里。
 */
struct ReportCell {
    int row;              // CELLINFOU.ROW1 / RPTTIMECELLU.CELLROW，从 0 起
    int col;              // CELLINFOU.COL / RPTTIMECELLU.CELLCOL，从 0 起
    qint64 cellId;        // CELLINFOU.CELLID，0 表示还没写进库
    qint64 timeCellId;    // RPTTIMECELLU.TIMECELLID，0 表示还没写进库
    int cellType;         // CELLINFOU.CELLTYPE
    int sigType;          // CELLINFOU.SIGTYPE
    int valueType;        // CELLINFOU.VALUETYPE
    qint64 signalId;      // CELLINFOU.SIGNALID
    qint64 linkId;        // CELLINFOU.LINKID，即 HTDAYSTORE.ID
    qint64 offsetTime;    // CELLINFOU.OFFSETTIME；时间单元格是 RPTTIMECELLU.OFFSETTIME
    int decimalPlaces;    // CELLINFOU.XIAOSHUWEI，库里为空时取库默认值 1
    QString signalName;   // CELLINFOU.SIGNALNAME
    QString bayName;      // CELLINFOU.BAYNAME
    QString equipName;    // CELLINFOU.EQUIPNAME
    QString text;         // CELLINFOU.COMMENT1（非公式单元格）
    QString formula;      // CELLINFOU.COMMENT1（公式单元格）
    /*
     * 本模块不解释的 CELLINFOU 列（CELLVALUE、BAYID、EQUIPID、UP、LOW、ADDID）读出时的原值，
     * 键是列名。保存时原样写回，空值仍为空，所以读进来再保存不丢列。
     */
    QVariantHash keptColumns;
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
        , timeCellId(0)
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

    /* 设计内容是否为空：空的文本单元格不写进库。 */
    bool isBlank() const
    {
        return cellType == kCellTypeText && text.isEmpty() && formula.isEmpty();
    }

    /* 清掉运行结果，设计内容不变。 */
    void clearRun()
    {
        displayText.clear();
        runValue = 0.0;
        hasRunValue = false;
        runMessage.clear();
        missing = false;
        hasError = false;
    }

    static QString colLetter(int colIndex);
    static bool parseCellRef(const QString &ref, int *rowOut, int *colOut);
};

/*
 * 按 Excel 的 ROUND 舍入：半数远离零。先按 15 位有效数字规整，
 * 所以 2.675 保留两位得 2.68（二进制里它是 2.67499…，直接舍入会得 2.67）。
 */
double roundReportNumber(double value, int digits);

/* REPORTTYPE 在界面上的名称：日报、月报、年报。 */
QString reportTypeTitle(int reportType);

/* VALUETYPE 在界面上的名称：时刻值、最大、最小、平均、累计、曲线点。 */
QString valueTypeTitle(int valueType);

/* 运行显示的数字格式。decimals 是 CELLINFOU.XIAOSHUWEI，0 表示整数，超出 0～10 的按边界取。 */
QString formatReportNumber(double value, int decimals);

} // namespace report
} // namespace arp

#endif
