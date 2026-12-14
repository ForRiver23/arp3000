#include "arp/studio/register_studio.h"

#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_validator.h"
#include "database_pages.h"
#include "database_section.h"
#include "maintenance_section.h"
#include "sequence_section.h"
#include "studio_ui.h"

namespace arp {
namespace studio {

void registerStudio(StudioRegistry *registry) {
    registry->addSection(SectionOrder::kDatabase, new DatabaseSection);
    registerDatabasePages(registry);
    registry->addFullCheck(SectionOrder::kDatabase, [](StudioContext *context) {
        if (context == nullptr || context->checkStore() == nullptr) {
            return;
        }
        reportValidationIssues(context, StudioUi::tr("数据库组态"),
                               validateDatabaseConfig(context->checkStore()),
                               StudioUi::tr("全库配置校验通过，未发现问题"));
    });
    registry->addRepairHook(SectionOrder::kDatabase, [](StudioContext *context) {
        if (context == nullptr || context->store() == nullptr) {
            return false;
        }
        DatabaseRepairReport report;
        QString error;
        if (!repairDatabaseConfig(context->store(), &report, &error)) {
            context->report(MessageLevel::Error, StudioUi::tr("数据库组态"),
                            StudioUi::tr("数据库配置自动修复失败：%1").arg(error));
            return false;
        }
        context->report(MessageLevel::Info, StudioUi::tr("数据库组态"),
                        StudioUi::tr("数据库配置自动修复完成：重算节点内点序号 %1 处，同步 61850 装置关联 %2 台")
                            .arg(report.seqInNode.totalUpdated())
                            .arg(report.synced61850Units));
        return true;
    });
    registry->addSection(SectionOrder::kSequence, new SequenceSection);
    registerSequencePages(registry);
}

void registerMaintenance(StudioRegistry *registry) {
    registry->addSection(SectionOrder::kMaintenance, new MaintenanceSection(registry));
    registerMaintenancePages(registry);
}

}  // namespace studio
}  // namespace arp
