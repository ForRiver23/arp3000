#include "arp/report/document.h"

#include "arp/report/constants.h"

#include <QHash>
#include <QObject>
#include <QSet>

#include <cmath>

namespace arp {
namespace report {

namespace {

const int kDefaultRows = 24;
const int kDefaultCols = 8;

} // namespace

/* qBound 按引用取参数，类内初始化的静态常量需要一处定义。 */
const int Document::kMaxRows;
const int Document::kMaxCols;

Document::Document()
    : m_rows(0)
    , m_cols(0)
    , m_maxMinMode(kStatModeFullSamples)
    , m_minutesOffset(0)
    , m_queryRangeCell(-1, -1)
    , m_timeAxis(kTimeAxisHorizontal)
{
    m_meta.REPORTTYPE = kReportTypeDaily;
    setTimeAxisOrientation(kTimeAxisHorizontal);
    resize(kDefaultRows, kDefaultCols);
}

Document Document::startingLayout(int reportType, const QString &name)
{
    Document doc;
    const int normalized = normalizeReportType(reportType);
    doc.m_meta.REPORTNAME = name;
    doc.m_meta.REPORTTYPE = normalized;
    doc.setTimeAxisOrientation(kTimeAxisVertical);
    const int slotCount = doc.reportType() == kReportTypeMonthly ? 31
                      : doc.reportType() == kReportTypeYearly ? 12 : 24;
    doc.resize(slotCount + 2, kDefaultCols);
    doc.cellAt(0, 0).text = QObject::tr("时间");
    for (int i = 0; i < slotCount; ++i) {
        Cell &cell = doc.cellAt(1 + i, 0);
        cell.cellType = kCellTypeTimeLabel;
        cell.offsetTime = i;
    }
    doc.cellAt(slotCount + 1, 0).text = QObject::tr("合计");
    return doc;
}

void Document::clear()
{
    *this = Document();
}

void Document::resize(int rows, int cols)
{
    rows = qBound(1, rows, kMaxRows);
    cols = qBound(1, cols, kMaxCols);
    QVector<Cell> cells(rows * cols);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < cols; ++col) {
            Cell &cell = cells[row * cols + col];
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
    /* 裁剪超出新网格边界的合并区域。 */
    QVector<CellSpan> kept;
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        if (span.row < 0 || span.col < 0 || span.row >= m_rows || span.col >= m_cols) {
            continue;
        }
        const int rs = qMin(span.rowSpan, m_rows - span.row);
        const int cs = qMin(span.colSpan, m_cols - span.col);
        if (rs > 1 || cs > 1) {
            kept.append(CellSpan(span.row, span.col, rs, cs));
        }
    }
    m_merges = kept;
}

namespace {

/* 一行（列）号插入、删除以后的新号；删掉了返回 -1。 */
int shiftedLine(int line, int index, int delta)
{
    if (line < index) {
        return line;
    }
    if (delta > 0) {
        return line + delta;
    }
    return line < index - delta ? -1 : line + delta;
}

/*
 * 区间 [first, last] 插入、删除以后的新区间：插在中间的撑大，删掉一部分的缩小，整个删掉的
 * first 写 -1。
 */
void shiftRange(int *first, int *last, int index, int delta)
{
    if (*first > *last) {
        const int tmp = *first;
        *first = *last;
        *last = tmp;
    }
    if (delta > 0) {
        *first = shiftedLine(*first, index, delta);
        *last = shiftedLine(*last, index, delta);
        return;
    }
    const int end = index - delta;
    if (*first >= index && *last < end) {
        *first = -1;
        return;
    }
    *first = *first < index ? *first : (*first >= end ? *first + delta : index);
    *last = *last < index ? *last : (*last >= end ? *last + delta : index - 1);
}

bool isRefChar(QChar ch)
{
    return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('.');
}

/* 从 pos 读一个 A1 式引用（列字母可带 $，行号可带 $）；读到时 pos 移到引用后面。 */
bool readRef(const QString &text, int *pos, int *row, int *col, QString *colPart, QString *rowPart)
{
    int i = *pos;
    const int start = i;
    if (i < text.size() && text.at(i) == QLatin1Char('$')) {
        ++i;
    }
    const int letters = i;
    while (i < text.size() && text.at(i).unicode() < 128 && text.at(i).isLetter()) {
        ++i;
    }
    if (i == letters || i - letters > 3) {
        return false;
    }
    const int colEnd = i;
    if (i < text.size() && text.at(i) == QLatin1Char('$')) {
        ++i;
    }
    const int digits = i;
    while (i < text.size() && text.at(i).unicode() < 128 && text.at(i).isDigit()) {
        ++i;
    }
    if (i == digits
        || (i < text.size() && (isRefChar(text.at(i)) || text.at(i) == QLatin1Char('(')))) {
        return false;
    }
    const QString plain = text.mid(letters, colEnd - letters) + text.mid(digits, i - digits);
    if (!Cell::parseCellRef(plain, row, col)) {
        return false;
    }
    *colPart = text.mid(start, colEnd - start);
    *rowPart = text.mid(colEnd, i - colEnd);
    *pos = i;
    return true;
}

QString refText(const QString &colPart, const QString &rowPart, int row, int col, bool rows)
{
    const QString dollarCol =
        colPart.startsWith(QLatin1Char('$')) ? QStringLiteral("$") : QString();
    const QString dollarRow =
        rowPart.startsWith(QLatin1Char('$')) ? QStringLiteral("$") : QString();
    return rows ? colPart + dollarRow + QString::number(row + 1)
                : dollarCol + Cell::colLetter(col) + rowPart;
}

/* 公式里的引用随插入、删除行（列）改，单格和区域（A1:B5）都改；引号里的字不动。 */
QString shiftFormula(const QString &formula, bool rows, int index, int delta)
{
    QString out;
    int i = 0;
    bool quoted = false;
    while (i < formula.size()) {
        const QChar ch = formula.at(i);
        if (ch == QLatin1Char('"')) {
            quoted = !quoted;
        }
        if (quoted || (i > 0 && isRefChar(formula.at(i - 1)))) {
            out += ch;
            ++i;
            continue;
        }
        int pos = i;
        int r1 = 0;
        int c1 = 0;
        QString colPart1;
        QString rowPart1;
        if (!readRef(formula, &pos, &r1, &c1, &colPart1, &rowPart1)) {
            out += ch;
            ++i;
            continue;
        }
        int r2 = r1;
        int c2 = c1;
        QString colPart2;
        QString rowPart2;
        bool range = false;
        int after = pos;
        if (pos < formula.size() && formula.at(pos) == QLatin1Char(':')) {
            after = pos + 1;
            range = readRef(formula, &after, &r2, &c2, &colPart2, &rowPart2);
        }
        if (range) {
            if (rows && r1 > r2) {
                qSwap(r1, r2);
                qSwap(rowPart1, rowPart2);
            } else if (!rows && c1 > c2) {
                qSwap(c1, c2);
                qSwap(colPart1, colPart2);
            }
        }
        int first = rows ? r1 : c1;
        int last = rows ? r2 : c2;
        if (range) {
            shiftRange(&first, &last, index, delta);
        } else {
            first = shiftedLine(first, index, delta);
            last = first;
        }
        if (first < 0) {
            out += QStringLiteral("#REF!");
        } else {
            out += refText(colPart1, rowPart1, rows ? first : r1, rows ? c1 : first, rows);
            if (range) {
                out += QLatin1Char(':');
                out += refText(colPart2, rowPart2, rows ? last : r2, rows ? c2 : last, rows);
            }
        }
        i = range ? after : pos;
    }
    return out;
}

/* 一个引用挪 dRow、dCol（带 $ 的那一半不动）；挪出表外返回空。 */
QString movedRef(const QString &colPart, const QString &rowPart, int row, int col, int dRow,
                 int dCol)
{
    const bool fixedCol = colPart.startsWith(QLatin1Char('$'));
    const bool fixedRow = rowPart.startsWith(QLatin1Char('$'));
    const int newRow = fixedRow ? row : row + dRow;
    const int newCol = fixedCol ? col : col + dCol;
    if (newRow < 0 || newCol < 0) {
        return QString();
    }
    return (fixedCol ? QStringLiteral("$") : QString()) + Cell::colLetter(newCol)
           + (fixedRow ? QStringLiteral("$") : QString()) + QString::number(newRow + 1);
}

QHash<int, int> shiftSizes(const QHash<int, int> &sizes, int index, int delta)
{
    QHash<int, int> out;
    for (QHash<int, int>::const_iterator it = sizes.constBegin(); it != sizes.constEnd(); ++it) {
        const int line = shiftedLine(it.key(), index, delta);
        if (line >= 0) {
            out.insert(line, it.value());
        }
    }
    return out;
}

} // namespace

QString Document::offsetFormula(const QString &formula, int dRow, int dCol)
{
    QString out;
    int i = 0;
    bool quoted = false;
    while (i < formula.size()) {
        const QChar ch = formula.at(i);
        if (ch == QLatin1Char('"')) {
            quoted = !quoted;
        }
        int pos = i;
        int row = 0;
        int col = 0;
        QString colPart;
        QString rowPart;
        if (quoted || (i > 0 && isRefChar(formula.at(i - 1)))
            || !readRef(formula, &pos, &row, &col, &colPart, &rowPart)) {
            out += ch;
            ++i;
            continue;
        }
        const QString moved = movedRef(colPart, rowPart, row, col, dRow, dCol);
        out += moved.isEmpty() ? QStringLiteral("#REF!") : moved;
        i = pos;
    }
    return out;
}

Document Document::copyArea(const QRect &area) const
{
    Document block;
    const QRect target = area.intersected(QRect(0, 0, m_cols, m_rows));
    if (!target.isValid()) {
        return block;
    }
    block.resize(target.height(), target.width());
    for (int r = 0; r < target.height(); ++r) {
        for (int c = 0; c < target.width(); ++c) {
            Cell cell = cellAt(target.top() + r, target.left() + c);
            cell.row = r;
            cell.col = c;
            block.cellAt(r, c) = cell;
        }
    }
    QVector<CellSpan> spans;
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        const QRect rect(span.col, span.row, span.colSpan, span.rowSpan);
        if (target.contains(rect)) {
            spans.append(CellSpan(span.row - target.top(), span.col - target.left(), span.rowSpan,
                                  span.colSpan));
        }
    }
    block.setMergedRanges(spans);
    return block;
}

int Document::pasteArea(const Document &block, int fromRow, int fromCol, int row,
                              int col)
{
    if (block.rowCount() <= 0 || block.colCount() <= 0
        || row >= m_rows || col >= m_cols
        || row <= -block.rowCount() || col <= -block.colCount()) {
        return 0;
    }
    int pasted = 0;
    const QRect target = QRect(col, row, block.colCount(), block.rowCount())
                             .intersected(QRect(0, 0, m_cols, m_rows));
    if (!target.isValid()) {
        return 0;
    }
    unmergeCells(target);
    for (int r = 0; r < target.height(); ++r) {
        const int dstRow = target.top() + r;
        const int srcRow = dstRow - row;
        for (int c = 0; c < target.width(); ++c) {
            const int dstCol = target.left() + c;
            const int srcCol = dstCol - col;
            if (!contains(dstRow, dstCol) || !block.contains(srcRow, srcCol)) {
                continue;
            }
            Cell cell = block.cellAt(srcRow, srcCol);
            cell.row = dstRow;
            cell.col = dstCol;
            cell.cellId = 0;
            cell.timeCellId = 0;
            cell.formula = offsetFormula(cell.formula, row - fromRow, col - fromCol);
            cell.clearRun();
            cellAt(dstRow, dstCol) = cell;
            ++pasted;
        }
    }
    const QVector<CellSpan> &spans = block.mergedRanges();
    for (int i = 0; i < spans.size(); ++i) {
        const CellSpan &span = spans.at(i);
        mergeCells(
            QRect(col + span.col, row + span.row, span.colSpan, span.rowSpan).intersected(target));
    }
    return pasted;
}

bool Document::insertRows(int index, int count)
{
    return count > 0 && shiftLines(true, index, count);
}

bool Document::removeRows(int index, int count)
{
    return count > 0 && shiftLines(true, index, -count);
}

bool Document::insertColumns(int index, int count)
{
    return count > 0 && shiftLines(false, index, count);
}

bool Document::removeColumns(int index, int count)
{
    return count > 0 && shiftLines(false, index, -count);
}

bool Document::shiftLines(bool rows, int index, int delta)
{
    const int lines = rows ? m_rows : m_cols;
    if (index < 0 || index > lines || (delta < 0 && index - delta > lines)) {
        return false;
    }
    const int newLines = lines + delta;
    if (newLines < 1 || newLines > (rows ? kMaxRows : kMaxCols)) {
        return false;
    }
    const int newRows = rows ? newLines : m_rows;
    const int newCols = rows ? m_cols : newLines;
    QVector<Cell> cells(newRows * newCols);
    for (int r = 0; r < newRows; ++r) {
        for (int c = 0; c < newCols; ++c) {
            cells[r * newCols + c].row = r;
            cells[r * newCols + c].col = c;
        }
    }
    for (int i = 0; i < m_cells.size(); ++i) {
        Cell cell = m_cells.at(i);
        const int line = shiftedLine(rows ? cell.row : cell.col, index, delta);
        if (line < 0) {
            continue;
        }
        if (rows) {
            cell.row = line;
        } else {
            cell.col = line;
        }
        if (!cell.formula.isEmpty()) {
            cell.formula = shiftFormula(cell.formula, rows, index, delta);
        }
        cells[cell.row * newCols + cell.col] = cell;
    }
    QVector<CellSpan> merges;
    for (int i = 0; i < m_merges.size(); ++i) {
        CellSpan span = m_merges.at(i);
        int first = rows ? span.row : span.col;
        int last = first + (rows ? span.rowSpan : span.colSpan) - 1;
        shiftRange(&first, &last, index, delta);
        if (first < 0) {
            continue;
        }
        if (rows) {
            span.row = first;
            span.rowSpan = last - first + 1;
        } else {
            span.col = first;
            span.colSpan = last - first + 1;
        }
        if (span.rowSpan > 1 || span.colSpan > 1) {
            merges.append(span);
        }
    }
    if (m_queryRangeCell.x() >= 0 && m_queryRangeCell.y() >= 0) {
        const int line =
            shiftedLine(rows ? m_queryRangeCell.y() : m_queryRangeCell.x(), index, delta);
        m_queryRangeCell = line < 0 ? QPoint(-1, -1)
                                    : (rows ? QPoint(m_queryRangeCell.x(), line)
                                            : QPoint(line, m_queryRangeCell.y()));
    }
    if (rows) {
        m_rowHeights = shiftSizes(m_rowHeights, index, delta);
    } else {
        m_colWidths = shiftSizes(m_colWidths, index, delta);
    }
    m_cells = cells;
    m_rows = newRows;
    m_cols = newCols;
    m_merges = merges;
    return true;
}

bool Document::contains(int row, int col) const
{
    return row >= 0 && col >= 0 && row < m_rows && col < m_cols;
}

QRect Document::usedRange() const
{
    int rows = 0;
    int cols = 0;
    for (int row = 0; row < m_rows; ++row) {
        for (int col = 0; col < m_cols; ++col) {
            if (!cellAt(row, col).isBlank()) {
                rows = qMax(rows, row + 1);
                cols = qMax(cols, col + 1);
            }
        }
    }
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        rows = qMax(rows, qMin(m_rows, span.row + span.rowSpan));
        cols = qMax(cols, qMin(m_cols, span.col + span.colSpan));
    }
    return rows > 0 && cols > 0 ? QRect(0, 0, cols, rows) : QRect();
}

Cell &Document::cellAt(int row, int col)
{
    return m_cells[row * m_cols + col];
}

const Cell &Document::cellAt(int row, int col) const
{
    return m_cells.at(row * m_cols + col);
}

void Document::setMergedRanges(const QVector<CellSpan> &merges)
{
    m_merges.clear();
    for (int i = 0; i < merges.size(); ++i) {
        const CellSpan &s = merges.at(i);
        mergeCells(QRect(s.col, s.row, s.colSpan, s.rowSpan));
    }
}

bool Document::mergeCells(const QRect &area)
{
    const QRect clipped = area.intersected(QRect(0, 0, m_cols, m_rows));
    if (!clipped.isValid() || (clipped.width() <= 1 && clipped.height() <= 1)) {
        return false;
    }
    /* 先去掉与新区域重叠的旧合并块，避免重叠冲突。 */
    unmergeCells(clipped);
    m_merges.append(CellSpan(clipped.top(), clipped.left(), clipped.height(), clipped.width()));
    return true;
}

bool Document::unmergeCells(const QRect &area)
{
    const QRect clipped = area.intersected(QRect(0, 0, m_cols, m_rows));
    if (!clipped.isValid()) {
        return false;
    }
    QVector<CellSpan> kept;
    bool removed = false;
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        const QRect rect(span.col, span.row, span.colSpan, span.rowSpan);
        if (rect.intersects(clipped)) {
            removed = true;
            continue;
        }
        kept.append(span);
    }
    if (removed) {
        m_merges = kept;
    }
    return removed;
}

CellSpan Document::spanAt(int row, int col) const
{
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        if (span.row == row && span.col == col) {
            return span;
        }
    }
    return CellSpan(row, col, 1, 1);
}

bool Document::isCoveredByMerge(int row, int col, int *anchorRow, int *anchorCol) const
{
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        if (row >= span.row && row < span.row + span.rowSpan
            && col >= span.col && col < span.col + span.colSpan) {
            if (row == span.row && col == span.col) {
                return false;
            }
            if (anchorRow != nullptr) {
                *anchorRow = span.row;
            }
            if (anchorCol != nullptr) {
                *anchorCol = span.col;
            }
            return true;
        }
    }
    return false;
}

void Document::setMaxMinMode(int mode)
{
    m_maxMinMode = mode == kStatModeHourlyClock ? kStatModeHourlyClock : kStatModeFullSamples;
}

void Document::setMinutesOffset(int minutes)
{
    m_minutesOffset = qBound(0, minutes, 59);
}

int Document::querySpan() const
{
    bool ok = false;
    const int value = static_cast<int>(
        qRound64(m_keptMeta.value(QStringLiteral("OFFSETTIME")).toString().toDouble(&ok)));
    return ok && value > 0 ? value : 0;
}

void Document::setQuerySpan(int span)
{
    if (span <= 0) {
        m_keptMeta.remove(QStringLiteral("OFFSETTIME"));
    } else {
        m_keptMeta.insert(QStringLiteral("OFFSETTIME"), QString::number(span));
    }
}

QDateTime Document::baseDateTime() const
{
    bool ok = false;
    const double raw = m_keptMeta.value(QStringLiteral("BASEDATE")).toString().toDouble(&ok);
    if (!ok || !std::isfinite(raw) || raw <= 0.0) {
        return QDateTime();
    }
    /* 按 Unix 秒存（超过 1e11 时兼容按毫秒解释）。 */
    const qint64 ms = raw > 1e11 ? qRound64(raw) : qRound64(raw) * 1000;
    return QDateTime::fromMSecsSinceEpoch(ms);
}

void Document::setBaseDateTime(const QDateTime &dateTime)
{
    if (!dateTime.isValid()) {
        m_keptMeta.remove(QStringLiteral("BASEDATE"));
    } else {
        m_keptMeta.insert(QStringLiteral("BASEDATE"), QString::number(dateTime.toSecsSinceEpoch()));
    }
}

bool Document::showQueryRange() const
{
    return m_keptMeta.value(QStringLiteral("ISQUERYSHOW")).toString().toDouble() == 1.0;
}

void Document::setShowQueryRange(bool show)
{
    m_keptMeta.insert(QStringLiteral("ISQUERYSHOW"), show ? QStringLiteral("1") : QStringLiteral("0"));
}

void Document::setQueryRangeCell(int row, int col)
{
    m_queryRangeCell = (row >= 0 && col >= 0) ? QPoint(col, row) : QPoint(-1, -1);
}

int Document::reportType() const
{
    return normalizeReportType(static_cast<int>(m_meta.REPORTTYPE));
}

int Document::timeAxisOrientation() const
{
    /* 若全表时间单元格严格排在单列或单行内（>= 2 个），直接从几何形状判定方向，对齐 NS3000-S。 */
    QSet<int> timeRows;
    QSet<int> timeCols;
    for (int i = 0; i < m_cells.size(); ++i) {
        const Cell &cell = m_cells.at(i);
        if (cell.cellType == kCellTypeTimeLabel) {
            timeRows.insert(cell.row);
            timeCols.insert(cell.col);
        }
    }
    if (timeCols.size() == 1 && timeRows.size() > 1) {
        return kTimeAxisVertical;
    }
    if (timeRows.size() == 1 && timeCols.size() > 1) {
        return kTimeAxisHorizontal;
    }
    return m_timeAxis;
}

void Document::setTimeAxisOrientation(int orientation)
{
    m_timeAxis = orientation == kTimeAxisHorizontal ? kTimeAxisHorizontal : kTimeAxisVertical;
}

void Document::syncLayoutColumns()
{
    const bool query = showQueryRange() && contains(m_queryRangeCell.y(), m_queryRangeCell.x());
    m_meta.ROWQUERY = query ? m_queryRangeCell.y() : 0;
    m_meta.COLQUERY = query ? m_queryRangeCell.x() : 0;
    int top = -1;
    int left = -1;
    for (int i = 0; i < m_cells.size(); ++i) {
        const Cell &cell = m_cells.at(i);
        if (cell.cellType == kCellTypeSignal) {
            top = top < 0 ? cell.row : qMin(top, cell.row);
            left = left < 0 ? cell.col : qMin(left, cell.col);
        }
    }
    if (top >= 0) {
        m_meta.ROWDATA = top;
        m_meta.COLDATA = left;
    }
}

void Document::clearRunResults()
{
    for (int i = 0; i < m_cells.size(); ++i) {
        m_cells[i].clearRun();
    }
}

int Document::printCopies() const
{
    bool ok = false;
    const double copies = m_keptMeta.value(QStringLiteral("PRINTCOPIES")).toString().toDouble(&ok);
    return ok && copies >= 1.0 ? static_cast<int>(qMin(copies, 99.0)) : 1;
}

void Document::setPrintCopies(int copies)
{
    m_keptMeta.insert(QStringLiteral("PRINTCOPIES"), QString::number(qBound(1, copies, 99)));
}

bool Document::autoPrint() const
{
    return m_keptMeta.value(QStringLiteral("ISAUTOPRINT")).toString().toDouble() == 1.0;
}

void Document::setAutoPrint(bool on)
{
    m_keptMeta.insert(QStringLiteral("ISAUTOPRINT"), on ? QStringLiteral("1") : QStringLiteral("0"));
}

QTime Document::printTime() const
{
    bool ok = false;
    const double days = m_keptMeta.value(QStringLiteral("PRINTTIME")).toString().toDouble(&ok);
    if (!ok || !std::isfinite(days)) {
        return QTime(0, 0);
    }
    const double fraction = days - std::floor(days);
    const int seconds = qBound(0, static_cast<int>(std::floor(fraction * 86400.0 + 0.5)), 86399);
    return QTime(0, 0).addSecs(seconds);
}

void Document::setPrintTime(const QTime &time)
{
    bool ok = false;
    const double days = m_keptMeta.value(QStringLiteral("PRINTTIME")).toString().toDouble(&ok);
    const double whole = ok && std::isfinite(days) ? std::floor(days) : 0.0;
    const double value = whole + QTime(0, 0).secsTo(time) / 86400.0;
    m_keptMeta.insert(QStringLiteral("PRINTTIME"), QString::number(value, 'g', 17));
}

QString Document::reportPeriodLabel() const
{
    return reportTypeTitle(reportType());
}

} // namespace report
} // namespace arp
