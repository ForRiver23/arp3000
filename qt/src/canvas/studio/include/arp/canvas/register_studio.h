#ifndef ARP_CANVAS_REGISTER_STUDIO_H
#define ARP_CANVAS_REGISTER_STUDIO_H

#include "arp/canvas/studio_export.h"

namespace arp {
namespace studio {
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace canvas {

/*
 * 组态工具的「图形组态」分区（库 arp_canvas_studio）：导航四个页签（图形、信号、设备、模板）
 * 和画面编辑页「picture:<PICID>」。由 arp_studio 的 main 调用。
 */
ARP_CANVAS_STUDIO_EXPORT void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace canvas
}  // namespace arp

#endif
