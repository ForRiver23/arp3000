#ifndef ARP_REPORT_REPORT_SIGNAL_MAPPER_H
#define ARP_REPORT_REPORT_SIGNAL_MAPPER_H

#include "arp/report/report_document.h"

#include <QRect>
#include <QVector>

namespace arp {
namespace report {

struct SignalBinding {
    qint64 signalId;
    int sigType;
    int valueType;
    qint64 linkId;
    QString signalName;
};

class ReportSignalMapper {
public:
    static int applyBindings(ReportDocument *document, const QRect &area,
                             const QVector<SignalBinding> &bindings, bool rowMajor);

    static QVector<QRect> previewCells(const QRect &area, int bindingCount, bool rowMajor);
};

} // namespace report
} // namespace arp

#endif
