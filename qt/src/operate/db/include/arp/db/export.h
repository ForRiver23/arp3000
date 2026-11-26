#ifndef ARP_DB_EXPORT_H
#define ARP_DB_EXPORT_H

#include <QtGlobal>

#if defined(ARP_DB_BUILD)
#  define ARP_DB_EXPORT Q_DECL_EXPORT
#elif defined(ARP_DB_SHARED)
#  define ARP_DB_EXPORT Q_DECL_IMPORT
#else
#  define ARP_DB_EXPORT
#endif

#endif  // ARP_DB_EXPORT_H
