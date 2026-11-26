#ifndef ARP_MODEL_EXPORT_H
#define ARP_MODEL_EXPORT_H

#include <QtGlobal>

#if defined(ARP_MODEL_BUILD)
#  define ARP_MODEL_EXPORT Q_DECL_EXPORT
#elif defined(ARP_MODEL_SHARED)
#  define ARP_MODEL_EXPORT Q_DECL_IMPORT
#else
#  define ARP_MODEL_EXPORT
#endif

#endif  // ARP_MODEL_EXPORT_H
