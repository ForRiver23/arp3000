#ifndef ARP_IMPORT_TRANSLATE_H
#define ARP_IMPORT_TRANSLATE_H

#include <QCoreApplication>
#include <QString>

namespace arp {
namespace import {

/* 与 ImportWizard 同类上下文，供 studio lupdate 合并中/英 .ts；不负责语言切换。 */
inline QString importTr(const char *text, const char *disambiguation = 0, int n = -1)
{
    return QCoreApplication::translate("ImportWizard", text, disambiguation, n);
}

} // namespace import
} // namespace arp

#endif
