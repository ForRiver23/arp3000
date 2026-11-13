#include "arp/report/report_run_engine.h"

#include "arp/report/report_constants.h"

#include <QObject>

namespace arp {
namespace report {

ReportRunEngine::ReportRunEngine(ReportDocument *document, const ReportDbCallbacks *callbacks)
    : m_document(document)
    , m_history(callbacks)
{
}

QString ReportRunEngine::formatNumber(double value, int decimals) const
{
    return QString::number(value, 'f', decimals > 0 ? decimals : 1);
}

void ReportRunEngine::fillSignalCells(const QDate &date, QString *error)
{
    if (m_document == 0) {
        return;
    }
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            if (cell.cellType != kCellTypeSignal) {
                continue;
            }
            const HistorySample sample = m_history.fetchForCell(cell, m_document->meta(), date, error);
            if (!sample.ok) {
                cell.missing = true;
                cell.displayText = QString::fromLatin1(kMissingDisplay);
            } else {
                cell.missing = false;
                cell.displayText = formatNumber(sample.value, cell.decimalPlaces);
            }
        }
    }
}

void ReportRunEngine::fillFormulaCells()
{
    if (m_document == 0) {
        return;
    }
    const QHash<QString, ReportCell> map = m_document->cellMap();
    ReportFormulaEngine engine(&map);
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            if (cell.cellType != kCellTypeFormula || cell.formula.trimmed().isEmpty()) {
                continue;
            }
            QString detail;
            const FormulaValue value = engine.evaluate(cell.formula, &detail);
            if (value.kind == FormulaValue::kMissing) {
                cell.hasError = true;
                cell.displayText = QString::fromLatin1(kMissingDisplay);
            } else if (value.kind == FormulaValue::kError) {
                cell.hasError = true;
                cell.displayText = QString::fromLatin1(kMissingDisplay);
            } else {
                cell.hasError = false;
                cell.displayText = formatNumber(value.number, cell.decimalPlaces);
            }
        }
    }
}

bool ReportRunEngine::runForDate(const QDate &date, QString *error)
{
    if (m_document == 0) {
        if (error != 0) {
            *error = QObject::tr("报表文档为空。");
        }
        return false;
    }
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            ReportCell &cell = m_document->cellAt(row, col);
            cell.displayText.clear();
            cell.missing = false;
            cell.hasError = false;
        }
    }
    fillSignalCells(date, error);
    fillFormulaCells();
    return true;
}

} // namespace report
} // namespace arp
