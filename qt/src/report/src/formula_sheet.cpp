#include "arp/report/formula_sheet.h"

#include "arp/report/cell.h"
#include "arp/report/constants.h"
#include "arp/report/document.h"

#include <QObject>

namespace arp {
namespace report {

namespace {

/* 公式引用公式的层数上限。按行优先求值时前面的单元格已缓存，正常报表远到不了这个深度；
 * 上限防止很长的引用链在 Windows 1 MB 主线程栈上溢出。 */
const int kMaxReferenceDepth = 256;

FormulaValue numberTextOrBlank(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (trimmed.isEmpty()) {
        return FormulaValue::makeBlank();
    }
    bool ok = false;
    const double value = trimmed.toDouble(&ok);
    return ok ? FormulaValue::makeNumber(value) : FormulaValue::makeText(text);
}

} // namespace

FormulaSheet::FormulaSheet(Document *document)
    : m_document(document)
    , m_engine(this)
    , m_depth(0)
{
    const int size = document == nullptr ? 0 : document->rowCount() * document->colCount();
    m_states.fill(State::Pending, size);
    m_results.resize(size);
}

FormulaValue FormulaSheet::cellValue(int row, int col)
{
    if (m_document == nullptr || row < 0 || col < 0 || row >= m_document->rowCount()
        || col >= m_document->colCount()) {
        return FormulaValue::makeBlank();
    }
    const Cell &cell = m_document->cellAt(row, col);
    switch (cell.cellType) {
    case kCellTypeFormula:
        return evaluateFormula(row, col);
    case kCellTypeSignal:
        if (cell.hasRunValue) {
            return FormulaValue::makeNumber(cell.runValue);
        }
        if (cell.hasRunText) {
            return FormulaValue::makeText(cell.displayText);
        }
        return FormulaValue::makeMissing();
    case kCellTypeTimeLabel:
        return FormulaValue::makeBlank();
    default:
        return numberTextOrBlank(cell.text);
    }
}

int FormulaSheet::rowCount() const
{
    return m_document == nullptr ? 0 : m_document->rowCount();
}

int FormulaSheet::colCount() const
{
    return m_document == nullptr ? 0 : m_document->colCount();
}

FormulaValue FormulaSheet::evaluateFormula(int row, int col)
{
    const int index = row * m_document->colCount() + col;
    const Cell &cell = m_document->cellAt(row, col);
    if (m_states.at(index) == State::Done) {
        return m_results.at(index);
    }
    if (m_states.at(index) == State::Running) {
        return FormulaValue::makeError(QObject::tr("循环引用：%1").arg(cell.cellKey()));
    }
    FormulaValue result;
    if (m_depth >= kMaxReferenceDepth) {
        result = FormulaValue::makeError(QObject::tr("公式引用层次过深：%1").arg(cell.cellKey()));
    } else {
        m_states[index] = State::Running;
        ++m_depth;
        result = m_engine.evaluate(cell.formula);
        --m_depth;
    }
    m_states[index] = State::Done;
    m_results[index] = result;
    return result;
}

void FormulaSheet::evaluateAll()
{
    if (m_document == nullptr) {
        return;
    }
    for (int row = 0; row < m_document->rowCount(); ++row) {
        for (int col = 0; col < m_document->colCount(); ++col) {
            if (m_document->cellAt(row, col).cellType != kCellTypeFormula) {
                continue;
            }
            const FormulaValue value = evaluateFormula(row, col);
            Cell &cell = m_document->cellAt(row, col);
            cell.hasRunValue = value.isNumber();
            cell.hasRunText = value.isText();
            cell.runValue = value.isNumber() ? value.number : 0.0;
            cell.missing = value.kind == FormulaValue::Kind::Missing;
            cell.hasError = value.kind == FormulaValue::Kind::Error;
            cell.runMessage = value.message;
            if (value.isNumber()) {
                cell.displayText = formatReportNumber(value.number, cell.decimalPlaces);
            } else if (value.isText()) {
                cell.displayText = value.text;
            } else {
                cell.displayText = QString::fromLatin1(kMissingDisplay);
            }
        }
    }
}

} // namespace report
} // namespace arp
