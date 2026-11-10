#ifndef ARP_STUDIO_REGISTER_STUDIO_H
#define ARP_STUDIO_REGISTER_STUDIO_H

namespace arp {
namespace studio {

class StudioRegistry;

/*
 * 本库自带的三个导航分区和它们的页面：
 *   数据库组态（二次设备模板配置、系统组态、厂站配置），
 *   程序化操作组态（操作票、设备状态组），
 *   系统维护（用户与权限、连接配置；数据导入、数据库维护的页由 arp_import、arp_dbmaint 注册）。
 * 数据经 StudioContext::store() 读写；没有接配置库时显示合成数据，不写库。
 */
void registerStudio(StudioRegistry *registry);

}  // namespace studio
}  // namespace arp

#endif
