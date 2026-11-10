#ifndef ARP_IMPORT_REGISTER_STUDIO_H
#define ARP_IMPORT_REGISTER_STUDIO_H

namespace arp {
namespace studio {
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace import {

/* 组态工具「系统维护 → 数据导入」的页（库 arp_import_studio，页面键 maint.import）：导入向导做成文档页。 */
void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace import
}  // namespace arp

#endif
