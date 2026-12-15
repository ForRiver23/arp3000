#include "arp/report/formula_engine.h"

#include "arp/calc/engine.h"
#include "arp/calc/excel_translator.h"

#include <QObject>
#include <QVector>
#include <QtGlobal>

namespace arp {
namespace report {

namespace {

/* 单次公式求值展开区域单元格总数硬上限：防止超大范围引用（如 A1:ZZ999999）导致 OOM 或卡死。 */
const qint64 kMaxRangeCells = 65536;

bool exceedsCellBudget(int firstRow, int lastRow, int firstCol, int lastCol, qint64 remaining,
                       qint64 *countOut)
{
    if (firstRow > lastRow || firstCol > lastCol) {
        if (countOut != nullptr) {
            *countOut = 0;
        }
        return false;
    }
    const qint64 rows = static_cast<qint64>(lastRow) - firstRow + 1;
    const qint64 cols = static_cast<qint64>(lastCol) - firstCol + 1;
    if (rows <= 0 || cols <= 0) {
        if (countOut != nullptr) {
            *countOut = 0;
        }
        return false;
    }
    if (rows > remaining || cols > remaining || rows > remaining / cols) {
        return true;
    }
    if (countOut != nullptr) {
        *countOut = rows * cols;
    }
    return false;
}

} // namespace

/* 编译好的公式：引擎里的句柄和引用表；语法错时句柄为 0，error 是原因。 */
struct FormulaEngine::Compiled {
    int handle = 0;
    calc::ExcelTranslation translation;
    QString error;
};

FormulaCellSource::~FormulaCellSource()
{
}

int FormulaCellSource::rowCount() const
{
    return -1;
}

int FormulaCellSource::colCount() const
{
    return -1;
}

FormulaEngine::FormulaEngine(FormulaCellSource *cells)
    : m_cells(cells)
    , m_engine(new calc::Engine)
{
    m_engine->setAllowTextResult(true);
}

FormulaEngine::~FormulaEngine()
{
}

QStringList FormulaEngine::supportedFunctions()
{
    return calc::ExcelTranslator::supportedFunctions();
}

QStringList FormulaEngine::unsupportedFunctionsWithAlternatives()
{
    return calc::ExcelTranslator::unsupportedFunctionsWithAlternatives();
}

const FormulaEngine::Compiled &FormulaEngine::compiled(const QString &expression)
{
    std::shared_ptr<Compiled> &slot = m_compiled[expression];
    if (!slot) {
        slot.reset(new Compiled);
        slot->handle = m_engine->compileExcel(expression, &slot->translation, &slot->error);
    }
    return *slot;
}

FormulaValue FormulaEngine::evaluate(const QString &expression)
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
    const bool usesRangeMeta = formula.translation.lua.contains(QLatin1String(".rows="));
    const int maxRows = m_cells == nullptr ? -1 : m_cells->rowCount();
    const int maxCols = m_cells == nullptr ? -1 : m_cells->colCount();
    qint64 totalRangeCells = 0;
    QVector<QVector<FormulaValue> > ranges;
    ranges.reserve(formula.translation.ranges.size());
    for (int i = 0; i < formula.translation.ranges.size(); ++i) {
        const calc::ExcelReference &ref = formula.translation.ranges.at(i);
        const qint64 remaining = kMaxRangeCells - totalRangeCells;
        if (usesRangeMeta) {
            /* VLOOKUP/INDEX/MATCH/ROWS/COLUMNS 依赖翻译期写入的行列数，按原始范围核对上限并保持列宽对齐。 */
            qint64 rawCells = 0;
            if (exceedsCellBudget(ref.row, ref.lastRow, ref.col, ref.lastCol, remaining,
                                  &rawCells)) {
                return FormulaValue::makeError(
                    QObject::tr("公式引用范围过大（超过 %1 格）").arg(kMaxRangeCells));
            }
            const int firstRow = maxRows >= 0 ? qMax(0, ref.row) : ref.row;
            const int lastRow = maxRows >= 0 ? qMin(ref.lastRow, maxRows - 1) : ref.lastRow;
            QVector<FormulaValue> values;
            if (firstRow <= lastRow && ref.col <= ref.lastCol) {
                const qint64 rowCount = static_cast<qint64>(lastRow) - firstRow + 1;
                const qint64 colCount = static_cast<qint64>(ref.lastCol) - ref.col + 1;
                values.reserve(static_cast<int>(rowCount * colCount));
                for (int row = firstRow; row <= lastRow; ++row) {
                    for (int col = ref.col; col <= ref.lastCol; ++col) {
                        if (m_cells == nullptr) {
                            values.append(FormulaValue::makeMissing());
                        } else if (maxCols >= 0 && (col < 0 || col >= maxCols)) {
                            values.append(FormulaValue::makeBlank());
                        } else {
                            values.append(m_cells->cellValue(row, col));
                        }
                    }
                }
                totalRangeCells += rowCount * colCount;
            }
            ranges.append(values);
            continue;
        }
        int firstRow = ref.row;
        int lastRow = ref.lastRow;
        int firstCol = ref.col;
        int lastCol = ref.lastCol;
        if (maxRows >= 0) {
            firstRow = qMax(0, firstRow);
            lastRow = qMin(lastRow, maxRows - 1);
        }
        if (maxCols >= 0) {
            firstCol = qMax(0, firstCol);
            lastCol = qMin(lastCol, maxCols - 1);
        }
        qint64 cellCount = 0;
        if (exceedsCellBudget(firstRow, lastRow, firstCol, lastCol, remaining, &cellCount)) {
            return FormulaValue::makeError(
                QObject::tr("公式引用范围过大（超过 %1 格）").arg(kMaxRangeCells));
        }
        QVector<FormulaValue> values;
        if (cellCount > 0) {
            values.reserve(static_cast<int>(cellCount));
            for (int row = firstRow; row <= lastRow; ++row) {
                for (int col = firstCol; col <= lastCol; ++col) {
                    values.append(m_cells == nullptr ? FormulaValue::makeMissing()
                                                     : m_cells->cellValue(row, col));
                }
            }
            totalRangeCells += cellCount;
        }
        ranges.append(values);
    }
    return m_engine->execute(formula.handle, cells, ranges);
}

} // namespace report
} // namespace arp
