#include "studio_modules.h"

#include "arp/canvas/register_studio.h"
#include "arp/commcfg/register_studio.h"
#include "arp/dbmaint/register_studio.h"
#include "arp/import/register_studio.h"
#include "arp/studio/studio_registry.h"

namespace arp {
namespace studio {

void registerOtherModules(StudioRegistry *registry) {
    arp::canvas::registerStudio(registry);
    arp::commcfg::registerStudio(registry);
    arp::import::registerStudio(registry);
    arp::dbmaint::registerStudio(registry);
}

}  // namespace studio
}  // namespace arp
