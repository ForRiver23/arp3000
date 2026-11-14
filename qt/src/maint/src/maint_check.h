#ifndef ARP_MAINT_MAINT_CHECK_H
#define ARP_MAINT_MAINT_CHECK_H

#include <QSize>
#include <QString>

namespace arp {
namespace maint {

/* --check：离屏建好外框，核对标题、只有「系统维护」分区、只给维护角色、各页能打开，通过返回 0。 */
int runMaintCheck();
/* --snap：整窗和各页截图（窗口不上屏）。 */
int runMaintSnap(const QString &file, const QSize &physical);
/* --layout-check：各页的版面检查。 */
int runMaintLayoutCheck(const QSize &physical);

}  // namespace maint
}  // namespace arp

#endif
