#ifndef ARP_CANVAS_CANVAS_I18N_H
#define ARP_CANVAS_CANVAS_I18N_H

// 与 studio 壳共用 Qt5 翻译域 arp_canvas；语言切换由上层加载 .qm，本模块不提供入口。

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
