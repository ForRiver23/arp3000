#ifndef ARP_REPORT_EXPORT_H
#define ARP_REPORT_EXPORT_H

#include <QtGlobal>

#if defined(ARP_REPORT_BUILD)
#define ARP_REPORT_EXPORT Q_DECL_EXPORT
#elif defined(ARP_REPORT_SHARED)
#define ARP_REPORT_EXPORT Q_DECL_IMPORT
#else
#define ARP_REPORT_EXPORT
#endif

#endif  // ARP_REPORT_EXPORT_H
