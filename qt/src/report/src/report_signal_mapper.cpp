#include "arp/report/report_signal_mapper.h"

#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"

namespace arp {
namespace report {

namespace {

QRect clipped(const ReportDocument &document, const QRect &area)
{
    return area.intersected(QRect(0, 0, document.colCount(), document.rowCount()));
}

void bindLegacy(ReportCell *cell, const HTDAYSTORE &registration, int valueType)
{
    const int row = cell->row;
    const int col = cell->col;
    const int decimals = cell->cellType == kCellTypeSignal ? cell->decimalPlaces : 2;
    const qint64 cellId = cell->cellId;
    *cell = ReportCell();
    cell->row = row;
    cell->col = col;
    cell->cellId = cellId;
    cell->cellType = kCellTypeSignal;
    cell->statType = 0;
    cell->linkId = registration.ID;
    cell->signalId = registration.SIGID;
    cell->sigType = static_cast<int>(registration.SIGTYPE);
    cell->valueType = valueType;
    cell->signalName = registration.SIGNAME;
    cell->bayName = registration.BAYNAME;
    cell->equipName = registration.EQUIPNAME;
    cell->decimalPlaces = decimals;
}

void bindStat(ReportCell *cell, const HTDAYSTORE &registration, int statType, qint64 offsetTime,
              int decimals, bool hasUpLimit, double upLimit, bool hasLowLimit, double lowLimit)
{
    const int row = cell->row;
    const int col = cell->col;
    const qint64 cellId = cell->cellId;
    const bool bold = cell->bold;
    const bool italic = cell->italic;
    const bool underline = cell->underline;
    const int hAlign = cell->hAlign;
    const int vAlign = cell->vAlign;
    const int fontSize = cell->fontSize;
    *cell = ReportCell();
    cell->row = row;
    cell->col = col;
    cell->cellId = cellId;
    cell->cellType = kCellTypeSignal;
    cell->statType = statType;
    cell->linkId = registration.ID;
    cell->signalId = registration.SIGID;
    cell->sigType = static_cast<int>(registration.SIGTYPE);
    cell->valueType = legacyValueTypeFromStat(statType);
    cell->offsetTime = offsetTime;
    cell->decimalPlaces = qBound(0, decimals, 10);
    cell->hasUpLimit = hasUpLimit;
    cell->upLimit = upLimit;
    cell->hasLowLimit = hasLowLimit;
    cell->lowLimit = lowLimit;
    cell->signalName = registration.SIGNAME;
    cell->bayName = registration.BAYNAME;
    cell->equipName = registration.EQUIPNAME;
    cell->bold = bold;
    cell->italic = italic;
    cell->underline = underline;
    cell->hAlign = hAlign;
    cell->vAlign = vAlign;
    cell->fontSize = fontSize;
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
                bindLegacy(&document->cellAt(row, target.left() + i), registrations.at(i), valueType);
                ++mapped;
            }
        } else {
            for (int col = target.left(); col <= target.right(); ++col) {
                bindLegacy(&document->cellAt(target.top() + i, col), registrations.at(i), valueType);
                ++mapped;
            }
        }
    }
    return mapped;
}

int ReportSignalMapper::applyStatBindings(ReportDocument *document, const QRect &area,
                                          const QList<HTDAYSTORE> &registrations, int statType,
                                          qint64 startOffset, int decimals, bool hasUpLimit,
                                          double upLimit, bool hasLowLimit, double lowLimit)
{
    if (document == nullptr || registrations.isEmpty() || !isStatCellType(statType)) {
        return 0;
    }
    const QRect target = clipped(*document, area);
    if (!target.isValid()) {
        return 0;
    }
    const bool vertical = document->timeAxisOrientation() == kTimeAxisVertical;
    const bool needsOffset = statTypeNeedsOffset(statType);
    const qint64 stepScale = statTypeIs15Min(statType) ? 15 : 1;
    const int lanes = vertical ? target.width() : target.height();
    int mapped = 0;
    for (int i = 0; i < registrations.size() && i < lanes; ++i) {
        if (vertical) {
            for (int step = 0; step < target.height(); ++step) {
                const qint64 offset = needsOffset ? (startOffset + step) * stepScale : 0;
                bindStat(&document->cellAt(target.top() + step, target.left() + i), registrations.at(i),
                         statType, offset, decimals, hasUpLimit, upLimit, hasLowLimit, lowLimit);
                ++mapped;
            }
        } else {
            for (int step = 0; step < target.width(); ++step) {
                const qint64 offset = needsOffset ? (startOffset + step) * stepScale : 0;
                bindStat(&document->cellAt(target.top() + i, target.left() + step), registrations.at(i),
                         statType, offset, decimals, hasUpLimit, upLimit, hasLowLimit, lowLimit);
                ++mapped;
            }
        }
    }
    return mapped;
}

int ReportSignalMapper::fillTimeAxis(ReportDocument *document, const QRect &area)
{
    return fillTimeAxis(document, area, 0, false);
}

int ReportSignalMapper::fillTimeAxis(ReportDocument *document, const QRect &area, qint64 startOffset,
                                     bool fifteenMinuteMode)
{
    if (document == nullptr) {
        return 0;
    }
    const QRect target = clipped(*document, area);
    if (!target.isValid()) {
        return 0;
    }
    bool vertical = document->timeAxisOrientation() == kTimeAxisVertical;
    if (target.width() == 1 && target.height() > 1) {
        vertical = true;
    } else if (target.height() == 1 && target.width() > 1) {
        vertical = false;
    }
    const bool encode15Min = fifteenMinuteMode && document->reportType() == kReportTypeDaily;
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
        cell.offsetTime = (encode15Min ? kTimeOffset15MinBase : 0) + startOffset + i;
    }
    return count;
}

int ReportSignalMapper::clearBindings(ReportDocument *document, const QRect &area)
{
    if (document == nullptr) {
        return 0;
    }
    const QRect target = clipped(*document, area);
    if (!target.isValid()) {
        return 0;
    }
    int cleared = 0;
    for (int row = target.top(); row <= target.bottom(); ++row) {
        for (int col = target.left(); col <= target.right(); ++col) {
            ReportCell &cell = document->cellAt(row, col);
            if (cell.isBlank() && cell.cellType == kCellTypeText) {
                continue;
            }
            const bool bold = cell.bold;
            const bool italic = cell.italic;
            const bool underline = cell.underline;
            const int hAlign = cell.hAlign;
            const int vAlign = cell.vAlign;
            const int fontSize = cell.fontSize;
            cell = ReportCell();
            cell.row = row;
            cell.col = col;
            cell.bold = bold;
            cell.italic = italic;
            cell.underline = underline;
            cell.hAlign = hAlign;
            cell.vAlign = vAlign;
            cell.fontSize = fontSize;
            ++cleared;
        }
    }
    return cleared;
}

} // namespace report
} // namespace arp
