#ifndef ARP_SCADA_EXPORT_H
#define ARP_SCADA_EXPORT_H

#include <QtGlobal>

#if defined(ARP_SCADA_RUN_BUILD)
#  define ARP_SCADA_RUN_EXPORT Q_DECL_EXPORT
#elif defined(ARP_SCADA_RUN_SHARED)
#  define ARP_SCADA_RUN_EXPORT Q_DECL_IMPORT
#else
#  define ARP_SCADA_RUN_EXPORT
#endif

#endif  // ARP_SCADA_EXPORT_H
