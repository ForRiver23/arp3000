#ifndef ARP_REPORT_REPORT_CELL_H
#define ARP_REPORT_REPORT_CELL_H

#include "arp/report/export.h"
#include "arp/report/report_constants.h"

#include <QList>
#include <QString>
#include <QVariantHash>

namespace arp {
namespace report {

/*
 * 报表的一个单元格。信号绑定对应 CELLINFOU 一行，时间单元格对应 RPTTIMECELLU 一行，
 * 完整版面（长公式、长文本、样式、合并格）一并存在 REPORTFILEINFOU。运行结果只在内存里。
 */
struct ARP_REPORT_EXPORT ReportCell {
    int row;              // CELLINFOU.ROW1 / RPTTIMECELLU.CELLROW，从 0 起
    int col;              // CELLINFOU.COL / RPTTIMECELLU.CELLCOL，从 0 起
    qint64 cellId;        // CELLINFOU.CELLID，0 表示还没写进库
    qint64 timeCellId;    // RPTTIMECELLU.TIMECELLID，0 表示还没写进库
    int cellType;         // 内存分类：kCellTypeText / Formula / Signal / TimeLabel / StaticNumber
    int statType;         // NS3000-S CELLINFOU.CELLTYPE 16 位统计码（4352～8966）；0 表示沿用旧 valueType
    int sigType;          // CELLINFOU.SIGTYPE
    int valueType;        // CELLINFOU.VALUETYPE（旧统计类型，0～5）
    qint64 signalId;      // CELLINFOU.SIGNALID
    qint64 linkId;        // CELLINFOU.LINKID，即 HTDAYSTORE.ID
    qint64 offsetTime;    // CELLINFOU.OFFSETTIME；时间单元格是 RPTTIMECELLU.OFFSETTIME
    int decimalPlaces;    // CELLINFOU.XIAOSHUWEI，库里为空时取库默认值 1
    double upLimit;       // CELLINFOU.UP（合格率/越上限率上限，默认 100）
    bool hasUpLimit;      // 库里 UP 非空或已设置
    double lowLimit;      // CELLINFOU.LOW（合格率/越下限率下限，默认 0）
    bool hasLowLimit;     // 库里 LOW 非空或已设置
    QString signalName;   // CELLINFOU.SIGNALNAME
    QString bayName;      // CELLINFOU.BAYNAME
    QString equipName;    // CELLINFOU.EQUIPNAME
    QString text;         // 文字（非公式单元格）
    QString formula;      // 公式（以 = 开头，可超过 50 字符，完整存在 REPORTFILEINFOU）
    /* 版面样式（存在 REPORTFILEINFOU 的 JSON 工作簿里，不新增库列）。 */
    bool bold;
    bool italic;
    bool underline;
    int hAlign;           // 0 自动、1 左、2 居中、3 右
    int vAlign;           // 0 自动、1 上、2 居中、3 下
    int fontSize;         // 0 默认字号
    /*
     * 本模块不解释的 CELLINFOU 列（CELLVALUE、BAYID、EQUIPID、ADDID）读出时的原值，
     * 键是列名。保存时原样写回，空值仍为空，所以读进来再保存不丢列。
     */
    QVariantHash keptColumns;
    QString displayText;
    /* 运行结果的数值，不经过小数位截断；公式引用它，不引用显示文字。 */
    double runValue;
    bool hasRunValue;
    bool hasRunText;      // 运行结果是文字或时刻串（非数值，如 "14:30:00"、"超限"）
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
        , statType(0)
        , sigType(0)
        , valueType(kValueTypeRealtime)
        , signalId(0)
        , linkId(0)
        , offsetTime(0)
        , decimalPlaces(1)
        , upLimit(100.0)
        , hasUpLimit(false)
        , lowLimit(0.0)
        , hasLowLimit(false)
        , bold(false)
        , italic(false)
        , underline(false)
        , hAlign(0)
        , vAlign(0)
        , fontSize(0)
        , runValue(0.0)
        , hasRunValue(false)
        , hasRunText(false)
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

    /* 设计内容是否为空：空的文本单元格不写进 CELLINFOU。 */
    bool isBlank() const
    {
        return cellType == kCellTypeText && text.isEmpty() && formula.isEmpty();
    }

    /* 单元格是否有非默认样式。 */
    bool hasStyle() const
    {
        return bold || italic || underline || hAlign != 0 || vAlign != 0 || fontSize > 0;
    }

    /* 换成空白文本格：位置和版面样式留着，内容和信号、时间关联都去掉。 */
    void clearKeepingStyle()
    {
        ReportCell blank;
        blank.row = row;
        blank.col = col;
        blank.bold = bold;
        blank.italic = italic;
        blank.underline = underline;
        blank.hAlign = hAlign;
        blank.vAlign = vAlign;
        blank.fontSize = fontSize;
        *this = blank;
    }

    /* 清掉运行结果，设计内容不变。 */
    void clearRun()
    {
        displayText.clear();
        runValue = 0.0;
        hasRunValue = false;
        hasRunText = false;
        runMessage.clear();
        missing = false;
        hasError = false;
    }

    static QString colLetter(int colIndex);
    static bool parseCellRef(const QString &ref, int *rowOut, int *colOut);
};

/*
 * 按 Excel 的 ROUND 舍入：半数远离零。先按 15 位有效数字规整，
 * 所以 2.675 保留两位得 2.68。用于 Excel 公式 ROUND，不用于报表显示截断。
 */
ARP_REPORT_EXPORT double roundReportNumber(double value, int digits);

/*
 * 按 NS3000-S 原行为截断到 digits 位小数（向零截断）。先按 15 位有效数字消除
 * IEEE-754 二进制误差，避免 45.8 被截成 45.79，同时保证 45.96 截断 1 位得 45.9。
 */
ARP_REPORT_EXPORT double truncateReportNumber(double value, int digits);

/* REPORTTYPE 在界面上的名称：日报、月报、年报，以及事件报表名称。 */
ARP_REPORT_EXPORT QString reportTypeTitle(int reportType);

/* 旧 VALUETYPE 在界面上的名称：时刻值、最大、最小、平均、累计、曲线点。 */
ARP_REPORT_EXPORT QString valueTypeTitle(int valueType);

/* NS3000-S 47 种 16 位统计码在界面上的名称。 */
ARP_REPORT_EXPORT QString statTypeTitle(int statType);

/* 给定周期（17/18/19）和信号类（遥测/遥脉），返回可选的 NS3000-S 统计码列表（按界面顺序）。 */
ARP_REPORT_EXPORT QList<int> statTypesFor(int reportType, int sigType);

/* 该统计码是否需要时段偏移（小时、15 分钟、日、月）；全周期极值/均值/合格率等返回 false。 */
ARP_REPORT_EXPORT bool statTypeNeedsOffset(int statType);

/* 该统计码是否按 15 分钟偏移编码（4361 遥测 15 分钟值、8456 电度 15 分钟表计数）。 */
ARP_REPORT_EXPORT bool statTypeIs15Min(int statType);

/* 该统计码是否按分钟偏移编码（4361 / 8456 / 8459）。 */
ARP_REPORT_EXPORT bool statTypeUsesMinutesOffset(int statType);

/* 该统计码的输出结果是否为时刻/日期字符串而非数值。 */
ARP_REPORT_EXPORT bool statTypeIsTimestamp(int statType);

/* 该统计码是否使用 CELLINFOU.UP / LOW 限值（合格率、越上限率、越下限率）。 */
ARP_REPORT_EXPORT bool statTypeUsesUpLow(int statType);

/* 将 NS3000-S 统计码映射到最接近的旧 VALUETYPE（0～5），用于同步写 CELLINFOU.VALUETYPE。 */
ARP_REPORT_EXPORT int legacyValueTypeFromStat(int statType);

/* 将旧 VALUETYPE 映射到对应的 NS3000-S 统计码。 */
ARP_REPORT_EXPORT int statTypeFromLegacy(int reportType, int sigType, int valueType, bool hasTimeSlot);

/* 设计态信号单元格的显示名称：优先展示 NS3000-S 统计码名称，否则沿用旧 valueTypeTitle。 */
ARP_REPORT_EXPORT QString signalCellLabel(const ReportCell &cell);

/* 运行显示的数字格式：按 NS3000-S 规则截断到 XIAOSHUWEI 位（0～10），去掉 -0.00 的负号。 */
ARP_REPORT_EXPORT QString formatReportNumber(double value, int decimals);

} // namespace report
} // namespace arp

#endif
