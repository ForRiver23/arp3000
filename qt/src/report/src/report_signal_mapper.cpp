#include "arp/report/report_signal_mapper.h"

#include "arp/report/report_constants.h"

namespace arp {
namespace report {

QVector<QRect> ReportSignalMapper::previewCells(const QRect &area, int bindingCount, bool rowMajor)
{
    QVector<QRect> cells;
    if (bindingCount <= 0 || !area.isValid()) {
        return cells;
    }
    int index = 0;
    if (rowMajor) {
        for (int row = area.top(); row <= area.bottom() && index < bindingCount; ++row) {
            for (int col = area.left(); col <= area.right() && index < bindingCount; ++col, ++index) {
                cells.append(QRect(col, row, 1, 1));
            }
        }
    } else {
        for (int col = area.left(); col <= area.right() && index < bindingCount; ++col) {
            for (int row = area.top(); row <= area.bottom() && index < bindingCount; ++row, ++index) {
                cells.append(QRect(col, row, 1, 1));
            }
        }
    }
    return cells;
}

int ReportSignalMapper::applyBindings(ReportDocument *document, const QRect &area,
                                      const QVector<SignalBinding> &bindings, bool rowMajor)
{
    if (document == nullptr || bindings.isEmpty() || !area.isValid()) {
        return 0;
    }
    const QVector<QRect> targets = previewCells(area, bindings.size(), rowMajor);
    const int count = qMin(targets.size(), bindings.size());
    for (int i = 0; i < count; ++i) {
        const QRect at = targets.at(i);
        ReportCell &cell = document->cellAt(at.top(), at.left());
        const SignalBinding &binding = bindings.at(i);
        cell.cellType = kCellTypeSignal;
        cell.signalId = binding.signalId;
        cell.sigType = binding.sigType;
        cell.valueType = binding.valueType;
        cell.linkId = binding.linkId;
        cell.signalName = binding.signalName;
    }
    return count;
}

} // namespace report
} // namespace arp
