#ifndef ARP_RTDB_EXPORT_H
#define ARP_RTDB_EXPORT_H

#include <QtGlobal>

#if defined(ARP_RTDB_BUILD)
#  define ARP_RTDB_EXPORT Q_DECL_EXPORT
#elif defined(ARP_RTDB_SHARED)
#  define ARP_RTDB_EXPORT Q_DECL_IMPORT
#else
#  define ARP_RTDB_EXPORT
#endif

#endif  // ARP_RTDB_EXPORT_H
