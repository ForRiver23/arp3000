#ifndef ARP_STUDIO_STUDIO_SNAP_H
#define ARP_STUDIO_STUDIO_SNAP_H

#include <QSize>
#include <QString>

namespace arp {
namespace studio {

/*
 * arp_studio --snap：合成数据、维护身份，窗口不上屏（WA_DontShowOnScreen），按 size 摆好外框，
 * 打开各分区的代表页。整窗存为 file；每个打开的页另存 <file 去扩展名>-page-<序号>.png。成功返回 0。
 */
int runStudioSnap(const QString &file, const QSize &size);

/*
 * arp_studio --layout-check：同 --snap 摆好外框、打开各分区的代表页，逐页切到前台做版面检查
 * （arp_ui::LayoutAudit），不存图。缩放由 QT_SCALE_FACTOR 决定。通过返回 0，问题逐条写到 stderr。
 */
int runStudioLayoutCheck(const QSize &size);

}  // namespace studio
}  // namespace arp

#endif
