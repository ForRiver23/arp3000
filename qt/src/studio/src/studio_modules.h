#ifndef ARP_STUDIO_STUDIO_MODULES_H
#define ARP_STUDIO_STUDIO_MODULES_H

#include "arp/studio/studio_app.h"

namespace arp {
namespace db {
class Database;
}
namespace studio {

class StudioRegistry;

/* 依次调用其他模块库的 registerStudio：图形组态、报表组态、通讯组态。系统维护（用户与权限、
 * 数据导入、数据库维护、连接配置）拆到了 arp_maint，组态工具不带。 */
void registerOtherModules(StudioRegistry *registry);

/* 组态工具 arp_studio：数据库组态、图形组态、报表组态、通讯组态、程序化操作组态。 */
StudioProduct studioProduct();

/* 示例库首次（库里无画面且尚未有组态修改版本）时写入合成主接线图，与合成点表同编号。 */
bool seedSamplePicture(arp::db::Database *db, QString *error);

}  // namespace studio
}  // namespace arp

#endif
