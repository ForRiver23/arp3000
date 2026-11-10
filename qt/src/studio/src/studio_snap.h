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

}  // namespace studio
}  // namespace arp

#endif
