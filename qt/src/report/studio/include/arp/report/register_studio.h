#ifndef ARP_REPORT_REGISTER_STUDIO_H
#define ARP_REPORT_REGISTER_STUDIO_H

#include "arp/report/studio_export.h"

namespace arp {

namespace studio {
class StudioRegistry;
}

namespace report {

/*
 * 组态工具的「报表组态」分区（库 arp_report_studio，docs/ui/rpt-window.md 第 2.2、3 节）：导航里是
 * 模板和按周期分组的报表，编辑页的键是 report:<REPORTID>、report:model:<REPORTMODEL.REPORTID>，
 * 内置模板是 report:builtin:<REPORTTYPE>（没有接库时也能打开来看）。由 arp_studio 调用；运行程序
 * arp_client 不链这个库，运行态和编辑态分在两个程序里。
 */
ARP_REPORT_STUDIO_EXPORT void registerStudio(arp::studio::StudioRegistry *registry);

} // namespace report
} // namespace arp

#endif
