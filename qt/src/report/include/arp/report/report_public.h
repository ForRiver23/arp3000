#ifndef ARP_REPORT_REPORT_PUBLIC_H
#define ARP_REPORT_REPORT_PUBLIC_H

#include "arp/report/report_page.h"

#include <QStringList>

namespace arp {
namespace report {

QStringList implementedFormulaFunctions();
QStringList unsupportedFormulaNotes();

} // namespace report
} // namespace arp

#endif
