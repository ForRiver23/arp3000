#ifndef ARP_UI_EXPORT_H
#define ARP_UI_EXPORT_H

#include <QtGlobal>

#if defined(ARP_UI_BUILD)
#  define ARP_UI_EXPORT Q_DECL_EXPORT
#elif defined(ARP_UI_SHARED)
#  define ARP_UI_EXPORT Q_DECL_IMPORT
#else
#  define ARP_UI_EXPORT
#endif

#endif  // ARP_UI_EXPORT_H
