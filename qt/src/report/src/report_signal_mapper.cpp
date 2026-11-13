#include "arp/report/report_signal_mapper.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"

namespace arp {
namespace report {

namespace {

QRect clipped(const ReportDocument &document, const QRect &area)
{
    return area.intersected(QRect(0, 0, document.colCount(), document.rowCount()));
}

void bind(ReportCell *cell, const HTDAYSTORE &registration, int valueType)
{
    const int row = cell->row;
    const int col = cell->col;
    const int decimals = cell->cellType == kCellTypeSignal ? cell->decimalPlaces : 2;
    /* 沿用原来的 CELLID：保存时是 UPDATE 而不是删了再插。 */
    const qint64 cellId = cell->cellId;
    *cell = ReportCell();
    cell->row = row;
    cell->col = col;
    cell->cellId = cellId;
    cell->cellType = kCellTypeSignal;
    cell->linkId = registration.ID;
    cell->signalId = registration.SIGID;
    cell->sigType = static_cast<int>(registration.SIGTYPE);
    cell->valueType = valueType;
    cell->signalName = registration.SIGNAME;
    cell->bayName = registration.BAYNAME;
    cell->equipName = registration.EQUIPNAME;
    cell->decimalPlaces = decimals;
}

} // namespace

int ReportSignalMapper::applyBindings(ReportDocument *document, const QRect &area,
                                      const QList<HTDAYSTORE> &registrations, int valueType)
{
    if (document == nullptr || registrations.isEmpty()) {
        return 0;
    }
    const QRect target = clipped(*document, area);
    if (!target.isValid()) {
        return 0;
    }
    const bool vertical = document->timeAxisOrientation() == kTimeAxisVertical;
    const int lanes = vertical ? target.width() : target.height();
    int mapped = 0;
    for (int i = 0; i < registrations.size() && i < lanes; ++i) {
        if (vertical) {
            for (int row = target.top(); row <= target.bottom(); ++row) {
                bind(&document->cellAt(row, target.left() + i), registrations.at(i), valueType);
                ++mapped;
            }
        } else {
            for (int col = target.left(); col <= target.right(); ++col) {
                bind(&document->cellAt(target.top() + i, col), registrations.at(i), valueType);
                ++mapped;
            }
        }
    }
    return mapped;
}

int ReportSignalMapper::fillTimeAxis(ReportDocument *document, const QRect &area)
{
    if (document == nullptr) {
        return 0;
    }
    const QRect target = clipped(*document, area);
    if (!target.isValid()) {
        return 0;
    }
    const bool vertical = document->timeAxisOrientation() == kTimeAxisVertical;
    const int count = vertical ? target.height() : target.width();
    for (int i = 0; i < count; ++i) {
        ReportCell &cell = vertical ? document->cellAt(target.top() + i, target.left())
                                    : document->cellAt(target.top(), target.left() + i);
        const int row = cell.row;
        const int col = cell.col;
        const qint64 timeCellId = cell.timeCellId;
        cell = ReportCell();
        cell.row = row;
        cell.col = col;
        cell.timeCellId = timeCellId;
        cell.cellType = kCellTypeTimeLabel;
        cell.offsetTime = i;
    }
    return count;
}

} // namespace report
} // namespace arp
