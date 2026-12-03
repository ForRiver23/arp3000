#ifndef ARP_REPORT_REPORT_DOCUMENT_H
#define ARP_REPORT_REPORT_DOCUMENT_H

#include "arp/report/export.h"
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
class ARP_REPORT_EXPORT ReportDocument {
public:
    /* 网格上限。库里的 ROW1、COL 超出时不建出巨大的网格。 */
    static const int kMaxRows = 2000;
    static const int kMaxCols = 256;

    ReportDocument();

    /*
     * 最简的版面：纵向时间轴，第一行是表头，A 列是一个周期的时间单元格（日报 0～23 时、月报
     * 1～31 日、年报 1～12 月），最后一行留作合计。报表页没打开报表时显示它，自检用它铺信号；
     * 新建报表按模板（ReportTemplateStore）。
     */
    static ReportDocument startingLayout(int reportType, const QString &name);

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
    /* 用到的范围：从 A1 到最后一个有内容的格（含合并区域），x=col, y=row；整张空表为空矩形。
     * 查看、导出 HTML、打印只排这一块，后面空着的行列不占地方。 */
    QRect usedRange() const;

    ReportCell &cellAt(int row, int col);
    const ReportCell &cellAt(int row, int col) const;

    /* 合并单元格（存在 REPORTFILEINFOU JSON 工作簿）。area 为 x=col, y=row。 */
    const QVector<CellSpan> &mergedRanges() const { return m_merges; }
    void setMergedRanges(const QVector<CellSpan> &merges);
    bool mergeCells(const QRect &area);
    bool unmergeCells(const QRect &area);

    /*
     * 插入、删除整行整列，同原报表工具的 F1J 表格：后面的格子跟着挪，合并格、列宽行高、查询时段格
     * 跟着挪，公式里的引用跟着改（引用的格子删掉了写 #REF!）。index 从 0 起；插入后超过最大行列数、
     * 删掉全部行列时不做，返回 false。
     */
    bool insertRows(int index, int count);
    bool removeRows(int index, int count);
    bool insertColumns(int index, int count);
    bool removeColumns(int index, int count);

    /*
     * 剪贴板（同 Excel）：copyArea 取出一块（大小同区域，内容、样式、信号和时间关联、里面的合并格，
     * 公式原样），pasteArea 把从 (fromRow, fromCol) 复制的一块贴到 (row, col) 起：库里的编号去掉
     * （贴出来的是新行），公式里不带 $ 的引用挪同样的行列数，挪出表外的写 #REF!；超出网格的部分
     * 不贴。返回贴了几格。
     */
    ReportDocument copyArea(const QRect &area) const;
    int pasteArea(const ReportDocument &block, int fromRow, int fromCol, int row, int col);
    /* 公式里不带 $ 的行号、列号挪 dRow、dCol。 */
    static QString offsetFormula(const QString &formula, int dRow, int dCol);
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
    /* 时间轴方向：时间单元格排成一列或一行时按它们的排法，否则按设的（存在工作簿里，缺省纵向）。 */
    int timeAxisOrientation() const;
    void setTimeAxisOrientation(int orientation);

    /*
     * 按原报表工具填 REPORTINFOU（REPORTMODEL 同）几列，行列从 0 起：
     *   ROWQUERY、COLQUERY  查询时段格（运行时写查询的起止时间），不写时都是 0；
     *   ROWDATA、COLDATA    数据区左上格，取信号格里最上一行、最左一列，没有信号格时沿用原值；
     *   ROWCAPTION、COLCAPTION 标题区起点，本模块不解释，原样保留。
     * 网格行列数、时间轴方向不占这几列，存在 REPORTFILEINFOU 的工作簿里。存库前调用。
     */
    void syncLayoutColumns();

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
    /* 插入（delta > 0）或删除（delta < 0）从 index 起的行（rows）或列。 */
    bool shiftLines(bool rows, int index, int delta);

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
    int m_timeAxis;
};

} // namespace report
} // namespace arp

#endif
