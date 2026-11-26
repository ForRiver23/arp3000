#ifndef ARP_CANVAS_EXPORT_H
#define ARP_CANVAS_EXPORT_H

#include <QtGlobal>

#if defined(ARP_CANVAS_BUILD)
#  define ARP_CANVAS_EXPORT Q_DECL_EXPORT
#elif defined(ARP_CANVAS_SHARED)
#  define ARP_CANVAS_EXPORT Q_DECL_IMPORT
#else
#  define ARP_CANVAS_EXPORT
#endif

#endif  // ARP_CANVAS_EXPORT_H
