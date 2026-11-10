#ifndef ARP_STUDIO_STUDIO_MODULES_H
#define ARP_STUDIO_STUDIO_MODULES_H

namespace arp {
namespace studio {

class StudioRegistry;

/* 依次调用其他模块库的 registerStudio：图形组态、通讯组态、数据导入、数据库维护。 */
void registerOtherModules(StudioRegistry *registry);

}  // namespace studio
}  // namespace arp

#endif
