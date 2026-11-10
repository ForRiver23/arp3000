#ifndef ARP_DBMAINT_REGISTER_STUDIO_H
#define ARP_DBMAINT_REGISTER_STUDIO_H

namespace arp {
namespace studio {
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace dbmaint {

/* 组态工具「系统维护 → 数据库维护」的页（库 arp_dbmaint_studio，页面键 maint.dbmaint）：版本、备份、历史清理等。 */
void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace dbmaint
}  // namespace arp

#endif
