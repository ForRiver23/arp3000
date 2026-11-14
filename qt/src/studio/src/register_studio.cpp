#include "arp/studio/register_studio.h"

#include "arp/studio/studio_registry.h"
#include "database_pages.h"
#include "database_section.h"
#include "maintenance_section.h"
#include "sequence_section.h"

namespace arp {
namespace studio {

void registerStudio(StudioRegistry *registry) {
    registry->addSection(SectionOrder::kDatabase, new DatabaseSection);
    registerDatabasePages(registry);
    registry->addSection(SectionOrder::kSequence, new SequenceSection);
    registerSequencePages(registry);
}

void registerMaintenance(StudioRegistry *registry) {
    registry->addSection(SectionOrder::kMaintenance, new MaintenanceSection(registry));
    registerMaintenancePages(registry);
}

}  // namespace studio
}  // namespace arp
