#ifndef ARP_REPORT_REPORT_PUBLIC_H
#define ARP_REPORT_REPORT_PUBLIC_H

#include "arp/report/report_db_callbacks.h"
#include "arp/report/report_page.h"

namespace arp {
namespace report {

/* Studio embeds ReportPage; database password is only read as ARP_DB_PASSWORD in operate/db. */
ReportPage *createReportPage(QWidget *parent, const ReportDbCallbacks *callbacks);

QStringList implementedFormulaFunctions();
QStringList unsupportedFormulaNotes();

} // namespace report
} // namespace arp

#endif
