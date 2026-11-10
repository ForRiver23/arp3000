#ifndef ARP_STUDIO_MAINTENANCE_SECTION_H
#define ARP_STUDIO_MAINTENANCE_SECTION_H

#include "arp/studio/navigator_section.h"

namespace arp {
namespace studio {

class StudioRegistry;

/*
 * 「系统维护」分区：用户与权限（maint.users）、数据导入（maint.import）、数据库维护（maint.dbmaint）、
 * 连接配置（maint.connection）。数据导入和数据库维护的页由 arp_import、arp_dbmaint 注册；
 * 没有注册的节点不显示。
 */
class MaintenanceSection : public NavigatorSection {
public:
    explicit MaintenanceSection(const StudioRegistry *registry);

    QString title() const override;
    QWidget *createWidget(StudioContext *context, QWidget *parent) override;
    QString selectedPageKey(QWidget *widget) const override;

private:
    const StudioRegistry *m_registry;
};

void registerMaintenancePages(StudioRegistry *registry);

}  // namespace studio
}  // namespace arp

#endif
