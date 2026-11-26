#ifndef ARP_WF_EXPORT_H
#define ARP_WF_EXPORT_H

#include <QtGlobal>

#if defined(ARP_WF_BUILD)
#  define ARP_WF_EXPORT Q_DECL_EXPORT
#elif defined(ARP_WF_SHARED)
#  define ARP_WF_EXPORT Q_DECL_IMPORT
#else
#  define ARP_WF_EXPORT
#endif

#endif  // ARP_WF_EXPORT_H
