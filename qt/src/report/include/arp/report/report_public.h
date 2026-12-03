#ifndef ARP_REPORT_REPORT_PUBLIC_H
#define ARP_REPORT_REPORT_PUBLIC_H

#include "arp/report/export.h"
#include "arp/report/report_page.h"

#include <QStringList>

namespace arp {
namespace report {

ARP_REPORT_EXPORT QStringList implementedFormulaFunctions();
ARP_REPORT_EXPORT QStringList unsupportedFormulaNotes();

} // namespace report
} // namespace arp

#endif
