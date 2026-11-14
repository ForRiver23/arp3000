#ifndef ARP_MAINT_MAINT_PRODUCT_H
#define ARP_MAINT_MAINT_PRODUCT_H

#include "arp/studio/studio_app.h"

namespace arp {
namespace maint {

/* 系统维护 arp_maint：组态工具的外框上只装「系统维护」分区（用户与权限、数据导入、数据库维护、
 * 连接配置），只给维护角色用。 */
arp::studio::StudioProduct maintProduct();

}  // namespace maint
}  // namespace arp

#endif
