#ifndef ARP_STUDIO_MAINTENANCE_SECTION_H
#define ARP_STUDIO_MAINTENANCE_SECTION_H

#include "arp/studio/navigator_section.h"

namespace arp {
namespace studio {

class StudioRegistry;

/*
 * 「系统维护」分区：用户与权限（maint.users）、数据库维护（maint.dbmaint）、连接配置
 * （maint.connection）。数据库维护的页由 arp_dbmaint 注册，它的六项（配置库导入……历史记录）是
 * 「数据库维护」下面的子节点，打开同一页、切到那一项；没有注册的节点不显示。数据导入在组态工具里做
 * （用户 2026-11-26「数据导入已在组态实现无需重复实现」），这里不再有。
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
