#ifndef ARP_REPORT_REPORT_DOCUMENT_H
#define ARP_REPORT_REPORT_DOCUMENT_H

#include "arp/report/report_cell.h"
#include "arp/report/report_schema.h"

#include <QDate>
#include <QHash>
#include <QVector>

namespace arp {
namespace report {

class ReportDocument {
public:
    ReportDocument();

    void clear();

    REPORTINFOU &meta() { return m_meta; }
    const REPORTINFOU &meta() const { return m_meta; }

    void setRowCount(int rows);
    void setColCount(int cols);
    int rowCount() const { return m_rows; }
    int colCount() const { return m_cols; }

    ReportCell &cellAt(int row, int col);
    const ReportCell cellAt(int row, int col) const;

    QVector<RPTTIMECELLU> &timeCells() { return m_timeCells; }
    const QVector<RPTTIMECELLU> &timeCells() const { return m_timeCells; }

    int timeAxisOrientation() const;
    void setTimeAxisOrientation(int orientation);

    QHash<QString, ReportCell> cellMap() const;

    void fromCellInfoRows(const QVector<CELLINFOU> &rows);
    QVector<CELLINFOU> toCellInfoRows() const;

    QString reportPeriodLabel() const;

private:
    REPORTINFOU m_meta;
    int m_rows;
    int m_cols;
    QVector<ReportCell> m_cells;
    QVector<RPTTIMECELLU> m_timeCells;
    int m_timeAxis;

    int indexOf(int row, int col) const;
};

} // namespace report
} // namespace arp

#endif
