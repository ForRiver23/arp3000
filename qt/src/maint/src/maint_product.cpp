#include "maint_product.h"

#include "arp/dbmaint/register_studio.h"
#include "arp/import/register_studio.h"
#include "arp/studio/register_studio.h"
#include "arp/studio/studio_registry.h"

#include <QCoreApplication>

namespace arp {
namespace maint {

arp::studio::StudioProduct maintProduct() {
    arp::studio::StudioProduct product;
    product.title = QCoreApplication::translate("arp::maint::Maint", "系统维护");
    product.program = QStringLiteral("arp_maint");
    product.summary = QCoreApplication::translate("arp::maint::Maint",
                                                  "用户与权限、数据导入、数据库维护与连接配置。");
    product.registerModules = [](arp::studio::StudioRegistry *registry) {
        arp::studio::registerMaintenance(registry);
        arp::import::registerStudio(registry);
        arp::dbmaint::registerStudio(registry);
    };
    product.maintenanceOnly = true;
    return product;
}

}  // namespace maint
}  // namespace arp
