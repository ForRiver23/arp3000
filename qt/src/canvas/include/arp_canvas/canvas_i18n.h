#ifndef ARP_CANVAS_CANVAS_I18N_H
#define ARP_CANVAS_CANVAS_I18N_H

// Visible strings use English sources in tr() / canvasTr() for studio Qt5 i18n.
// Translation catalogs live under qt/i18n/ (studio); this module has no .ts or locale switch.

#include <QCoreApplication>
#include <QString>

namespace arp {
namespace canvas {

inline QString canvasTr(const char *sourceText, const char *disambiguation = 0, int n = -1)
{
    return QCoreApplication::translate("arp_canvas", sourceText, disambiguation, n);
}

} // namespace canvas
} // namespace arp

#endif
