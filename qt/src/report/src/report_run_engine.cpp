#include "arp/report/report_run_engine.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_formula_sheet.h"

#include <QObject>

namespace arp {
namespace report {

ReportRunEngine::ReportRunEngine(ReportDocument *document, arp::db::Database *db)
    : m_document(document)
    , m_history(db)
{
}

void ReportRunEngine::fillSignalCells(const QDate &date, QString *error)
{
    if (m_document == nullptr) {
        return;
    }
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            if (cell.cellType != kCellTypeSignal) {
                continue;
            }
            const HistorySample sample = m_history.fetchForCell(cell, date, error);
            if (!sample.ok) {
                cell.missing = true;
                cell.displayText = QString::fromLatin1(kMissingDisplay);
            } else {
                cell.missing = false;
                cell.hasRunValue = true;
                cell.runValue = sample.value;
                cell.displayText = formatReportNumber(sample.value, cell.decimalPlaces);
            }
        }
    }
}

bool ReportRunEngine::runForDate(const QDate &date, QString *error)
{
    if (m_document == nullptr) {
        if (error != nullptr) {
            *error = QObject::tr("报表文档为空。");
        }
        return false;
    }
    m_document->clearRunResults();
    fillSignalCells(date, error);
    ReportFormulaSheet sheet(m_document);
    sheet.evaluateAll();
    return true;
}

} // namespace report
} // namespace arp
