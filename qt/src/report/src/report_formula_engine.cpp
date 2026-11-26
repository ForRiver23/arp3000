#include "arp/report/report_formula_engine.h"

#include "arp/calc/engine.h"
#include "arp/calc/excel_translator.h"

#include <QVector>

namespace arp {
namespace report {

/* 编译好的公式：引擎里的句柄和引用表；语法错时句柄为 0，error 是原因。 */
struct ReportFormulaEngine::Compiled {
    int handle = 0;
    calc::ExcelTranslation translation;
    QString error;
};

FormulaCellSource::~FormulaCellSource()
{
}

ReportFormulaEngine::ReportFormulaEngine(FormulaCellSource *cells)
    : m_cells(cells)
    , m_engine(new calc::Engine)
{
    m_engine->setAllowTextResult(true);
}

ReportFormulaEngine::~ReportFormulaEngine()
{
}

QStringList ReportFormulaEngine::supportedFunctions()
{
    return calc::ExcelTranslator::supportedFunctions();
}

QStringList ReportFormulaEngine::unsupportedFunctionsWithAlternatives()
{
    return calc::ExcelTranslator::unsupportedFunctionsWithAlternatives();
}

const ReportFormulaEngine::Compiled &ReportFormulaEngine::compiled(const QString &expression)
{
    std::shared_ptr<Compiled> &slot = m_compiled[expression];
    if (!slot) {
        slot.reset(new Compiled);
        slot->handle = m_engine->compileExcel(expression, &slot->translation, &slot->error);
    }
    return *slot;
}

FormulaValue ReportFormulaEngine::evaluate(const QString &expression)
{
    if (!m_engine->isReady()) {
        return FormulaValue::makeError(m_engine->initError());
    }
    const Compiled &formula = compiled(expression);
    if (formula.handle == 0) {
        return FormulaValue::makeError(formula.error);
    }
    /* 先取齐引用的值；取值时可能递归算别的公式单元格，这时 Lua 还没开始执行。 */
    QVector<FormulaValue> cells;
    for (int i = 0; i < formula.translation.cells.size(); ++i) {
        const calc::ExcelReference &ref = formula.translation.cells.at(i);
        cells.append(m_cells == nullptr ? FormulaValue::makeMissing() : m_cells->cellValue(ref.row, ref.col));
    }
    QVector<QVector<FormulaValue> > ranges;
    for (int i = 0; i < formula.translation.ranges.size(); ++i) {
        const calc::ExcelReference &ref = formula.translation.ranges.at(i);
        QVector<FormulaValue> values;
        for (int row = ref.row; row <= ref.lastRow; ++row) {
            for (int col = ref.col; col <= ref.lastCol; ++col) {
                values.append(m_cells == nullptr ? FormulaValue::makeMissing() : m_cells->cellValue(row, col));
            }
        }
        ranges.append(values);
    }
    return m_engine->execute(formula.handle, cells, ranges);
}

} // namespace report
} // namespace arp
