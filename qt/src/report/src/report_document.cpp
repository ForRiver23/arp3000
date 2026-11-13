#include "arp/report/report_document.h"

#include "arp/report/report_constants.h"

#include <QObject>

namespace arp {
namespace report {

namespace {

const int kDefaultRows = 24;
const int kDefaultCols = 8;

} // namespace

/* qBound 按引用取参数，类内初始化的静态常量需要一处定义。 */
const int ReportDocument::kMaxRows;
const int ReportDocument::kMaxCols;

ReportDocument::ReportDocument()
    : m_rows(0)
    , m_cols(0)
{
    m_meta.REPORTTYPE = kReportTypeDaily;
    setTimeAxisOrientation(kTimeAxisHorizontal);
    resize(kDefaultRows, kDefaultCols);
}

ReportDocument ReportDocument::startingLayout(int reportType, const QString &name)
{
    ReportDocument doc;
    doc.m_meta.REPORTNAME = name;
    doc.m_meta.REPORTTYPE = reportType;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    const int slotCount = doc.reportType() == kReportTypeMonthly ? 31
                      : doc.reportType() == kReportTypeYearly ? 12 : 24;
    doc.resize(slotCount + 2, kDefaultCols);
    doc.cellAt(0, 0).text = QObject::tr("时间");
    for (int i = 0; i < slotCount; ++i) {
        ReportCell &cell = doc.cellAt(1 + i, 0);
        cell.cellType = kCellTypeTimeLabel;
        cell.offsetTime = i;
    }
    doc.cellAt(slotCount + 1, 0).text = QObject::tr("合计");
    return doc;
}

void ReportDocument::clear()
{
    *this = ReportDocument();
}

void ReportDocument::resize(int rows, int cols)
{
    rows = qBound(1, rows, kMaxRows);
    cols = qBound(1, cols, kMaxCols);
    QVector<ReportCell> cells(rows * cols);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            ReportCell &cell = cells[row * cols + col];
            if (row < m_rows && col < m_cols) {
                cell = m_cells.at(row * m_cols + col);
            }
            cell.row = row;
            cell.col = col;
        }
    }
    m_cells = cells;
    m_rows = rows;
    m_cols = cols;
    m_meta.ROWDATA = rows;
    m_meta.COLDATA = cols;
}

bool ReportDocument::contains(int row, int col) const
{
    return row >= 0 && col >= 0 && row < m_rows && col < m_cols;
}

ReportCell &ReportDocument::cellAt(int row, int col)
{
    return m_cells[row * m_cols + col];
}

const ReportCell &ReportDocument::cellAt(int row, int col) const
{
    return m_cells.at(row * m_cols + col);
}

int ReportDocument::reportType() const
{
    const int type = static_cast<int>(m_meta.REPORTTYPE);
    return type == kReportTypeMonthly || type == kReportTypeYearly ? type : kReportTypeDaily;
}

int ReportDocument::timeAxisOrientation() const
{
    return m_meta.COLQUERY > 0 && m_meta.ROWQUERY <= 0 ? kTimeAxisVertical : kTimeAxisHorizontal;
}

void ReportDocument::setTimeAxisOrientation(int orientation)
{
    const bool vertical = orientation == kTimeAxisVertical;
    m_meta.ROWQUERY = vertical ? 0 : 1;
    m_meta.COLQUERY = vertical ? 1 : 0;
}

void ReportDocument::clearRunResults()
{
    for (int i = 0; i < m_cells.size(); ++i) {
        m_cells[i].clearRun();
    }
}

QString ReportDocument::reportPeriodLabel() const
{
    return reportTypeTitle(reportType());
}

} // namespace report
} // namespace arp
