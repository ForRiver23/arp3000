#ifndef ARP_DBMAINT_REGISTER_STUDIO_H
#define ARP_DBMAINT_REGISTER_STUDIO_H

#include "arp/dbmaint/studio_export.h"

namespace arp {
namespace studio {
class StudioRegistry;
}
}  // namespace arp

namespace arp {
namespace dbmaint {

/* 系统维护 arp_maint「数据库维护」的页（库 arp_dbmaint_studio，页面键 maint.dbmaint）：导入导出、版本、
 * 备份恢复、历史清理与记录；focusObject 的键（"import"……"history"）切到其中一项。 */
ARP_DBMAINT_STUDIO_EXPORT void registerStudio(arp::studio::StudioRegistry *registry);

}  // namespace dbmaint
}  // namespace arp

#endif
