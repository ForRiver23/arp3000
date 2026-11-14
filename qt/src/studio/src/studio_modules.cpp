#include "studio_modules.h"

#include "arp/canvas/register_studio.h"
#include "arp/commcfg/register_studio.h"
#include "arp/studio/register_studio.h"
#include "arp/studio/studio_registry.h"
#include "studio_ui.h"

namespace arp {
namespace studio {

void registerOtherModules(StudioRegistry *registry) {
    arp::canvas::registerStudio(registry);
    arp::commcfg::registerStudio(registry);
}

StudioProduct studioProduct() {
    StudioProduct product;
    product.title = StudioUi::tr("组态工具");
    product.program = QStringLiteral("arp_studio");
    product.summary = StudioUi::tr("数据库组态、图形组态、通讯组态与程序化操作组态。");
    product.registerModules = [](StudioRegistry *registry) {
        registerStudio(registry);
        registerOtherModules(registry);
    };
    return product;
}

}  // namespace studio
}  // namespace arp
