#ifndef ARP_REPORT_REPORT_DOCUMENT_H
#define ARP_REPORT_REPORT_DOCUMENT_H

#include "arp/report/report_cell.h"
#include "arp/report/report_schema.h"

#include <QDateTime>
#include <QHash>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QTime>
#include <QVariantHash>
#include <QVector>

namespace arp {
namespace report {

/* 合并单元格区域（行列从 0 起，rowSpan/colSpan >= 1 且至少一个 > 1）。 */
struct CellSpan {
    int row;
    int col;
    int rowSpan;
    int colSpan;

    CellSpan()
        : row(0)
        , col(0)
        , rowSpan(1)
        , colSpan(1)
    {
    }

    CellSpan(int r, int c, int rs, int cs)
        : row(r)
        , col(c)
        , rowSpan(rs)
        , colSpan(cs)
    {
    }

    bool operator==(const CellSpan &other) const
    {
        return row == other.row && col == other.col && rowSpan == other.rowSpan
               && colSpan == other.colSpan;
    }
};

/*
 * 一张报表：REPORTINFOU 一行加上它的单元格网格与版面工作簿（合并格、样式、列宽行高、统计口径）。
 * 网格大小对应 ROWDATA、COLDATA；完整版面（含超过 50 字符的公式和文本）随报表存进 REPORTFILEINFOU。
 */
class ReportDocument {
public:
    /* 网格上限。库里的 ROW1、COL 超出时不建出巨大的网格。 */
    static const int kMaxRows = 2000;
    static const int kMaxCols = 256;

    ReportDocument();

    /*
     * 新建报表的起始版面：纵向时间轴，第一行是表头，A 列是一个周期的时间单元格
     * （日报 0～23 时、月报 1～31 日、年报 1～12 月），最后一行留作合计。
     */
    static ReportDocument startingLayout(int reportType, const QString &name);

    /* 按 REPORTMODEL 模板记录生成起始版面（带默认跨度、行列数、打印份数与查询区设置）。 */
    static ReportDocument startingLayout(const REPORTMODEL &model, const QString &name);

    void clear();

    REPORTINFOU &meta() { return m_meta; }
    const REPORTINFOU &meta() const { return m_meta; }

    /*
     * 本模块不解释的 REPORTINFOU 列（SITEID、BASEDATE、OFFSETTIME、ROWCAPTION、COLCAPTION、
     * ISQUERYSHOW、ISAUTOPRINT、PRINTTIME、PRINTCOPIES、REFRESHSEQCOL）读出时的原值，
     * 键是列名。保存时原样写回，空值仍为空。
     */
    QVariantHash &keptMetaColumns() { return m_keptMeta; }
    const QVariantHash &keptMetaColumns() const { return m_keptMeta; }

    /* 改网格大小，保留落在新网格里的单元格与合并区域。超出上限的按上限取。 */
    void resize(int rows, int cols);
    void setRowCount(int rows) { resize(rows, m_cols); }
    void setColCount(int cols) { resize(m_rows, cols); }
    int rowCount() const { return m_rows; }
    int colCount() const { return m_cols; }
    bool contains(int row, int col) const;

    ReportCell &cellAt(int row, int col);
    const ReportCell &cellAt(int row, int col) const;

    /* 合并单元格（存在 REPORTFILEINFOU JSON 工作簿）。area 为 x=col, y=row。 */
    const QVector<CellSpan> &mergedRanges() const { return m_merges; }
    void setMergedRanges(const QVector<CellSpan> &merges);
    bool mergeCells(const QRect &area);
    bool unmergeCells(const QRect &area);
    CellSpan spanAt(int row, int col) const;
    bool isCoveredByMerge(int row, int col, int *anchorRow = nullptr, int *anchorCol = nullptr) const;

    /* 列宽与行高（像素，0 或不存在表示自动）。存在 REPORTFILEINFOU JSON 工作簿。 */
    QHash<int, int> &columnWidths() { return m_colWidths; }
    const QHash<int, int> &columnWidths() const { return m_colWidths; }
    QHash<int, int> &rowHeights() { return m_rowHeights; }
    const QHash<int, int> &rowHeights() const { return m_rowHeights; }

    /* 极值/均值统计口径（kStatModeFullSamples=0 全部有效点，kStatModeHourlyClock=1 仅 24 整点）。 */
    int maxMinMode() const { return m_maxMinMode; }
    void setMaxMinMode(int mode);

    /* 整点分钟偏移（0～59，默认 0，对应原系统 MinutesOffset）。 */
    int minutesOffset() const { return m_minutesOffset; }
    void setMinutesOffset(int minutes);

    /* 自定义查询跨度（REPORTINFOU.OFFSETTIME：0 表示整周期默认 24/当月天数/12）。 */
    int querySpan() const;
    void setQuerySpan(int span);

    /* 最近一次查询起点（REPORTINFOU.BASEDATE，Unix 秒数；无效表示未设置）。 */
    QDateTime baseDateTime() const;
    void setBaseDateTime(const QDateTime &dateTime);

    /* 查询时间范围展示开关（ISQUERYSHOW=1）及写入位置（行列从 0 起，(-1,-1) 表示不写入）。 */
    bool showQueryRange() const;
    void setShowQueryRange(bool show);
    QPoint queryRangeCell() const { return m_queryRangeCell; }
    void setQueryRangeCell(int row, int col);

    int reportType() const;
    int timeAxisOrientation() const;
    void setTimeAxisOrientation(int orientation);

    void clearRunResults();

    /*
     * 打印设置，存在本模块原样保留的 REPORTINFOU 列里（keptMetaColumns），没改过时空值仍为空。
     *  - 份数 PRINTCOPIES：空或小于 1 时按 1 份；
     *  - 自动打印 ISAUTOPRINT：1 为打开；
     *  - 自动打印的时刻 PRINTTIME（FLOAT）：按 OLE 日期解读（自 1899-12-30 起的天数，小数部分是一天里的时刻），
     *    只用小数部分；改时刻时保留整数部分。
     */
    int printCopies() const;
    void setPrintCopies(int copies);
    bool autoPrint() const;
    void setAutoPrint(bool on);
    QTime printTime() const;
    void setPrintTime(const QTime &time);

    QString reportPeriodLabel() const;

private:
    REPORTINFOU m_meta;
    QVariantHash m_keptMeta;
    int m_rows;
    int m_cols;
    QVector<ReportCell> m_cells;
    QVector<CellSpan> m_merges;
    QHash<int, int> m_colWidths;
    QHash<int, int> m_rowHeights;
    int m_maxMinMode;
    int m_minutesOffset;
    QPoint m_queryRangeCell;
};

} // namespace report
} // namespace arp

#endif
