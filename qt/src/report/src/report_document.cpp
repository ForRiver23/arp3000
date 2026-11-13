#include "arp/report/report_document.h"

#include "arp/report/report_constants.h"

#include <QObject>

namespace arp {
namespace report {

ReportDocument::ReportDocument()
    : m_rows(24)
    , m_cols(8)
    , m_timeAxis(kTimeAxisHorizontal)
{
    m_meta.REPORTTYPE = kReportTypeDaily;
    m_cells.resize(m_rows * m_cols);
    for (int row = 0; row < m_rows; ++row) {
        for (int col = 0; col < m_cols; ++col) {
            ReportCell &cell = cellAt(row, col);
            cell.row = row;
            cell.col = col;
        }
    }
}

void ReportDocument::clear()
{
    *this = ReportDocument();
}

void ReportDocument::setRowCount(int rows)
{
    if (rows < 1) {
        rows = 1;
    }
    const QVector<ReportCell> old = m_cells;
    const int oldRows = m_rows;
    const int oldCols = m_cols;
    m_rows = rows;
    m_cells.resize(m_rows * m_cols);
    for (int row = 0; row < m_rows; ++row) {
        for (int col = 0; col < m_cols; ++col) {
            ReportCell &cell = cellAt(row, col);
            cell.row = row;
            cell.col = col;
            if (row < oldRows && col < oldCols) {
                cell = old.at(row * oldCols + col);
            }
        }
    }
    m_meta.ROWDATA = m_rows;
}

void ReportDocument::setColCount(int cols)
{
    if (cols < 1) {
        cols = 1;
    }
    const QVector<ReportCell> old = m_cells;
    const int oldRows = m_rows;
    const int oldCols = m_cols;
    m_cols = cols;
    m_cells.resize(m_rows * m_cols);
    for (int row = 0; row < m_rows; ++row) {
        for (int col = 0; col < m_cols; ++col) {
            ReportCell &cell = cellAt(row, col);
            cell.row = row;
            cell.col = col;
            if (row < oldRows && col < oldCols) {
                cell = old.at(row * oldCols + col);
            }
        }
    }
    m_meta.COLDATA = m_cols;
}

int ReportDocument::indexOf(int row, int col) const
{
    return row * m_cols + col;
}

ReportCell &ReportDocument::cellAt(int row, int col)
{
    return m_cells[indexOf(row, col)];
}

const ReportCell ReportDocument::cellAt(int row, int col) const
{
    return m_cells.at(indexOf(row, col));
}

int ReportDocument::timeAxisOrientation() const
{
    return m_timeAxis;
}

void ReportDocument::setTimeAxisOrientation(int orientation)
{
    m_timeAxis = orientation;
    if (orientation == kTimeAxisHorizontal) {
        m_meta.ROWQUERY = 1;
        m_meta.COLQUERY = 0;
    } else {
        m_meta.ROWQUERY = 0;
        m_meta.COLQUERY = 1;
    }
}

QHash<QString, ReportCell> ReportDocument::cellMap() const
{
    QHash<QString, ReportCell> map;
    for (int i = 0; i < m_cells.size(); ++i) {
        const ReportCell &cell = m_cells.at(i);
        map.insert(cell.cellKey(), cell);
    }
    return map;
}

void ReportDocument::fromCellInfoRows(const QVector<CELLINFOU> &rows)
{
    for (int i = 0; i < rows.size(); ++i) {
        const CELLINFOU &src = rows.at(i);
        const int row = static_cast<int>(src.ROW1);
        const int col = static_cast<int>(src.COL);
        if (row < 0 || col < 0 || row >= m_rows || col >= m_cols) {
            if (row + 1 > m_rows) {
                setRowCount(row + 1);
            }
            if (col + 1 > m_cols) {
                setColCount(col + 1);
            }
        }
        ReportCell &cell = cellAt(static_cast<int>(src.ROW1), static_cast<int>(src.COL));
        cell.cellId = src.CELLID;
        cell.cellType = static_cast<int>(src.CELLTYPE);
        cell.sigType = static_cast<int>(src.SIGTYPE);
        cell.valueType = static_cast<int>(src.VALUETYPE);
        cell.signalId = src.SIGNALID;
        cell.linkId = src.LINKID;
        cell.offsetTime = src.OFFSETTIME;
        cell.decimalPlaces = static_cast<int>(src.XIAOSHUWEI > 0 ? src.XIAOSHUWEI : 1);
        cell.text = src.COMMENT1;
        if (cell.cellType == kCellTypeFormula) {
            cell.formula = src.COMMENT1;
        }
    }
}

QVector<CELLINFOU> ReportDocument::toCellInfoRows() const
{
    QVector<CELLINFOU> rows;
    qint64 nextId = 1;
    for (int i = 0; i < m_cells.size(); ++i) {
        const ReportCell &cell = m_cells.at(i);
        CELLINFOU row;
        row.CELLID = cell.cellId > 0 ? cell.cellId : nextId++;
        row.REPORTID = m_meta.REPORTID;
        row.COL = cell.col;
        row.ROW1 = cell.row;
        row.LINKID = cell.linkId;
        row.CELLTYPE = cell.cellType;
        row.OFFSETTIME = cell.offsetTime;
        row.VALUETYPE = cell.valueType;
        row.SIGNALID = cell.signalId;
        row.SIGTYPE = cell.sigType;
        row.XIAOSHUWEI = cell.decimalPlaces;
        if (cell.cellType == kCellTypeFormula) {
            row.COMMENT1 = cell.formula;
        } else {
            row.COMMENT1 = cell.text;
        }
        rows.append(row);
    }
    return rows;
}

QString ReportDocument::reportPeriodLabel() const
{
    switch (static_cast<int>(m_meta.REPORTTYPE)) {
    case kReportTypeMonthly:
        return QObject::tr("月报");
    case kReportTypeYearly:
        return QObject::tr("年报");
    case kReportTypeDaily:
    default:
        return QObject::tr("日报");
    }
}

} // namespace report
} // namespace arp
