#ifndef ARP_STUDIO_REGISTER_STUDIO_H
#define ARP_STUDIO_REGISTER_STUDIO_H

#include "arp/studio/export.h"

namespace arp {
namespace studio {

class StudioRegistry;

/*
 * 组态工具 arp_studio 用的、本库自带的两个导航分区和它们的页面：
 *   数据库组态（二次设备模板配置、系统组态、厂站配置），
 *   程序化操作组态（操作票、设备状态组）。
 * 数据经 StudioContext::store() 读写；没有接配置库时显示合成数据，不写库。
 */
ARP_STUDIO_CORE_EXPORT void registerStudio(StudioRegistry *registry);

/*
 * 系统维护 arp_maint 用的「系统维护」分区：用户与权限、连接配置两页由本库注册；数据库维护的页
 * 由 arp_dbmaint 的 registerStudio 注册，没有注册的节点不显示。
 */
ARP_STUDIO_CORE_EXPORT void registerMaintenance(StudioRegistry *registry);

}  // namespace studio
}  // namespace arp

#endif
