#include "arp/report/report_document.h"

#include "arp/report/report_constants.h"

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
const int ReportDocument::kMaxRows;
const int ReportDocument::kMaxCols;

ReportDocument::ReportDocument()
    : m_rows(0)
    , m_cols(0)
    , m_maxMinMode(kStatModeFullSamples)
    , m_minutesOffset(0)
    , m_queryRangeCell(-1, -1)
{
    m_meta.REPORTTYPE = kReportTypeDaily;
    setTimeAxisOrientation(kTimeAxisHorizontal);
    resize(kDefaultRows, kDefaultCols);
}

ReportDocument ReportDocument::startingLayout(int reportType, const QString &name)
{
    ReportDocument doc;
    const int normalized = normalizeReportType(reportType);
    doc.m_meta.REPORTNAME = name;
    doc.m_meta.REPORTTYPE = normalized;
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

ReportDocument ReportDocument::startingLayout(const REPORTMODEL &model, const QString &name)
{
    const int normalized = normalizeReportType(static_cast<int>(model.REPORTTYPE));
    ReportDocument doc = startingLayout(normalized, name);
    const int rows = model.ROWDATA > 0 ? static_cast<int>(model.ROWDATA) : doc.rowCount();
    const int cols = model.COLDATA > 0 ? static_cast<int>(model.COLDATA) : doc.colCount();
    if (rows > doc.rowCount() || cols > doc.colCount()) {
        doc.resize(qMax(rows, doc.rowCount()), qMax(cols, doc.colCount()));
    }
    if (model.OFFSETTIME > 0) {
        doc.setQuerySpan(static_cast<int>(model.OFFSETTIME));
    }
    if (model.PRINTCOPIES > 1) {
        doc.setPrintCopies(static_cast<int>(model.PRINTCOPIES));
    }
    if (model.ISAUTOPRINT == 1) {
        doc.setAutoPrint(true);
    }
    if (model.ISQUERYSHOW == 1) {
        doc.setShowQueryRange(true);
    }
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

void ReportDocument::setMergedRanges(const QVector<CellSpan> &merges)
{
    m_merges.clear();
    for (int i = 0; i < merges.size(); ++i) {
        const CellSpan &s = merges.at(i);
        mergeCells(QRect(s.col, s.row, s.colSpan, s.rowSpan));
    }
}

bool ReportDocument::mergeCells(const QRect &area)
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

bool ReportDocument::unmergeCells(const QRect &area)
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

CellSpan ReportDocument::spanAt(int row, int col) const
{
    for (int i = 0; i < m_merges.size(); ++i) {
        const CellSpan &span = m_merges.at(i);
        if (span.row == row && span.col == col) {
            return span;
        }
    }
    return CellSpan(row, col, 1, 1);
}

bool ReportDocument::isCoveredByMerge(int row, int col, int *anchorRow, int *anchorCol) const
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

void ReportDocument::setMaxMinMode(int mode)
{
    m_maxMinMode = mode == kStatModeHourlyClock ? kStatModeHourlyClock : kStatModeFullSamples;
}

void ReportDocument::setMinutesOffset(int minutes)
{
    m_minutesOffset = qBound(0, minutes, 59);
}

int ReportDocument::querySpan() const
{
    bool ok = false;
    const int value = static_cast<int>(
        qRound64(m_keptMeta.value(QStringLiteral("OFFSETTIME")).toString().toDouble(&ok)));
    return ok && value > 0 ? value : 0;
}

void ReportDocument::setQuerySpan(int span)
{
    if (span <= 0) {
        m_keptMeta.remove(QStringLiteral("OFFSETTIME"));
    } else {
        m_keptMeta.insert(QStringLiteral("OFFSETTIME"), QString::number(span));
    }
}

QDateTime ReportDocument::baseDateTime() const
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

void ReportDocument::setBaseDateTime(const QDateTime &dateTime)
{
    if (!dateTime.isValid()) {
        m_keptMeta.remove(QStringLiteral("BASEDATE"));
    } else {
        m_keptMeta.insert(QStringLiteral("BASEDATE"), QString::number(dateTime.toSecsSinceEpoch()));
    }
}

bool ReportDocument::showQueryRange() const
{
    return m_keptMeta.value(QStringLiteral("ISQUERYSHOW")).toString().toDouble() == 1.0;
}

void ReportDocument::setShowQueryRange(bool show)
{
    m_keptMeta.insert(QStringLiteral("ISQUERYSHOW"), show ? QStringLiteral("1") : QStringLiteral("0"));
}

void ReportDocument::setQueryRangeCell(int row, int col)
{
    m_queryRangeCell = (row >= 0 && col >= 0) ? QPoint(col, row) : QPoint(-1, -1);
}

int ReportDocument::reportType() const
{
    return normalizeReportType(static_cast<int>(m_meta.REPORTTYPE));
}

int ReportDocument::timeAxisOrientation() const
{
    /* 若全表时间单元格严格排在单列或单行内（>= 2 个），直接从几何形状判定方向，对齐 NS3000-S。 */
    QSet<int> timeRows;
    QSet<int> timeCols;
    for (int i = 0; i < m_cells.size(); ++i) {
        const ReportCell &cell = m_cells.at(i);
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

int ReportDocument::printCopies() const
{
    bool ok = false;
    const double copies = m_keptMeta.value(QStringLiteral("PRINTCOPIES")).toString().toDouble(&ok);
    return ok && copies >= 1.0 ? static_cast<int>(qMin(copies, 99.0)) : 1;
}

void ReportDocument::setPrintCopies(int copies)
{
    m_keptMeta.insert(QStringLiteral("PRINTCOPIES"), QString::number(qBound(1, copies, 99)));
}

bool ReportDocument::autoPrint() const
{
    return m_keptMeta.value(QStringLiteral("ISAUTOPRINT")).toString().toDouble() == 1.0;
}

void ReportDocument::setAutoPrint(bool on)
{
    m_keptMeta.insert(QStringLiteral("ISAUTOPRINT"), on ? QStringLiteral("1") : QStringLiteral("0"));
}

QTime ReportDocument::printTime() const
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

void ReportDocument::setPrintTime(const QTime &time)
{
    bool ok = false;
    const double days = m_keptMeta.value(QStringLiteral("PRINTTIME")).toString().toDouble(&ok);
    const double whole = ok && std::isfinite(days) ? std::floor(days) : 0.0;
    const double value = whole + QTime(0, 0).secsTo(time) / 86400.0;
    m_keptMeta.insert(QStringLiteral("PRINTTIME"), QString::number(value, 'g', 17));
}

QString ReportDocument::reportPeriodLabel() const
{
    return reportTypeTitle(reportType());
}

} // namespace report
} // namespace arp
