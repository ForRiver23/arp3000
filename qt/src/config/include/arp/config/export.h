#ifndef ARP_CONFIG_EXPORT_H
#define ARP_CONFIG_EXPORT_H

#include <QtGlobal>

#if defined(ARP_CONFIG_BUILD)
#  define ARP_CONFIG_EXPORT Q_DECL_EXPORT
#elif defined(ARP_CONFIG_SHARED)
#  define ARP_CONFIG_EXPORT Q_DECL_IMPORT
#else
#  define ARP_CONFIG_EXPORT
#endif

#endif  // ARP_CONFIG_EXPORT_H
