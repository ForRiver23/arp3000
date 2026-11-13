#ifndef ARP_REPORT_REPORT_EXPORTER_H
#define ARP_REPORT_REPORT_EXPORTER_H

#include "arp/report/report_document.h"

#include <QString>

class QWidget;

namespace arp {
namespace report {

class ReportExporter {
public:
    static bool exportCsv(const ReportDocument &document, bool runValues, const QString &filePath, QString *error);
    static bool exportHtml(const ReportDocument &document, bool runValues, const QString &filePath, QString *error);
    static bool printViaHtmlPreview(const ReportDocument &document, bool runValues, QWidget *parent, QString *error);
};

} // namespace report
} // namespace arp

#endif
