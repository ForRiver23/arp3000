#ifndef ARP_STUDIO_STUDIO_SNAPSHOT_H
#define ARP_STUDIO_STUDIO_SNAPSHOT_H

#include "arp/studio/export.h"

#include <QSize>
#include <QString>
#include <QStringList>

namespace arp {
namespace studio {

class StudioApp;
class StudioWindow;

/* 截图（--snap）和版面检查（--layout-check）的共用部分，组态工具和系统维护两个程序都用。 */

/* 处理掉排队的事件（版面、重画）。 */
ARP_STUDIO_CORE_EXPORT void settleEvents();
/* physical 是屏幕的物理像素；逻辑尺寸要除以设备像素比，截出的图才正好是 physical。 */
ARP_STUDIO_CORE_EXPORT QSize snapLogicalSize(const QSize &physical);
/* 合成数据、维护身份，窗口不上屏，按屏幕摆好外框，逐个打开 keys 里注册了的页，导航切到标题为
 * section 的分区（空串不切）。失败返回 nullptr 并给出原因。 */
ARP_STUDIO_CORE_EXPORT StudioWindow *openSampleWindow(StudioApp *app, const QSize &physical, const QStringList &keys,
                               const QString &section, QString *error);
/* 整窗存为 file，每个文档页另存 <file>-page-<序号>.png。 */
ARP_STUDIO_CORE_EXPORT bool saveWindowSnaps(StudioWindow *window, const QString &file, QString *error);
/* 每一页切到前台做版面检查（属性栏、页内工具条随页变），问题去重，前面带页签名。 */
ARP_STUDIO_CORE_EXPORT QStringList auditWindowPages(StudioWindow *window, const QSize &physical);
/* 不询问地关掉外框。 */
ARP_STUDIO_CORE_EXPORT void closeSampleWindow(StudioWindow *window);

}  // namespace studio
}  // namespace arp

#endif
