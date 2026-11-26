#ifndef ARP_CALC_EXPORT_H
#define ARP_CALC_EXPORT_H

#include <QtGlobal>

#if defined(ARP_CALC_BUILD)
#  define ARP_CALC_EXPORT Q_DECL_EXPORT
#elif defined(ARP_CALC_SHARED)
#  define ARP_CALC_EXPORT Q_DECL_IMPORT
#else
#  define ARP_CALC_EXPORT
#endif

#endif  // ARP_CALC_EXPORT_H
