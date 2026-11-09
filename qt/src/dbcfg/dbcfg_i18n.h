#ifndef ARP_DBCFG_I18N_H
#define ARP_DBCFG_I18N_H

#include <QCoreApplication>
#include <QString>

namespace arp {
namespace dbcfg {

/* 非 QObject 代码中的界面文案，与 studio lupdate 上下文 arp.dbcfg 对齐。 */
inline QString dbcfgTr(const char *text, const char *comment = 0)
{
    return QCoreApplication::translate("arp.dbcfg", text, comment);
}

} // namespace dbcfg
} // namespace arp

#endif
