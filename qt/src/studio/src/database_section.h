#ifndef ARP_STUDIO_DATABASE_SECTION_H
#define ARP_STUDIO_DATABASE_SECTION_H

#include "arp/studio/navigator_section.h"

namespace arp {
namespace studio {

/*
 * 配置导航的「数据库组态」分区，树的结构按 NS3000 组态工具：
 *   二次设备模板配置（模板列表）→ 各模板（CFGUNITMODEL 和以模板名为表名的模板点表）
 *   系统组态 → 系统参数（SYSINFOTABLE、WFHOSTCFG、CFGWFSYSPARAM 的参数页）、网络配置（RTNODEINFO）
 *   厂站配置 → 厂站（CFGSITE）→ 二次设备配置（RTUNITINFO）、间隔配置（CFGBAY → 间隔内装置）
 * 树上的名字都取自数据行。配置库缓存变化时整树重建，展开状态和选中保持。
 */
class DatabaseSection : public NavigatorSection {
public:
    QString title() const override;
    QWidget *createWidget(StudioContext *context, QWidget *parent) override;
    QString selectedPageKey(QWidget *widget) const override;
};

}  // namespace studio
}  // namespace arp

#endif
