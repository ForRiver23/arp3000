#ifndef ARP_REPORT_REPORT_DOCUMENT_H
#define ARP_REPORT_REPORT_DOCUMENT_H

#include "arp/report/report_cell.h"
#include "arp/report/report_schema.h"

#include <QString>
#include <QVariantHash>
#include <QVector>

namespace arp {
namespace report {

/*
 * 一张报表：REPORTINFOU 一行加上它的单元格网格。网格大小对应 ROWDATA、COLDATA，
 * 时间轴方向对应 ROWQUERY、COLQUERY。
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

    /* 改网格大小，保留落在新网格里的单元格。超出上限的按上限取。 */
    void resize(int rows, int cols);
    void setRowCount(int rows) { resize(rows, m_cols); }
    void setColCount(int cols) { resize(m_rows, cols); }
    int rowCount() const { return m_rows; }
    int colCount() const { return m_cols; }
    bool contains(int row, int col) const;

    ReportCell &cellAt(int row, int col);
    const ReportCell &cellAt(int row, int col) const;

    int reportType() const;
    int timeAxisOrientation() const;
    void setTimeAxisOrientation(int orientation);

    void clearRunResults();

    QString reportPeriodLabel() const;

private:
    REPORTINFOU m_meta;
    QVariantHash m_keptMeta;
    int m_rows;
    int m_cols;
    QVector<ReportCell> m_cells;
};

} // namespace report
} // namespace arp

#endif
