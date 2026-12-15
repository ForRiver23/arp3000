#ifndef ARP_FRONT_DISPATCH_FORWARD_CONFIG_H
#define ARP_FRONT_DISPATCH_FORWARD_CONFIG_H

#include "arp/front/export.h"
#include "arp/front/port_config.h"

#include <QtCore/QSet>
#include <QtCore/QVector>

namespace arp {
namespace config {
struct ConfigSnapshot;
}  // namespace config

namespace front {

// 按配置快照装配对上监控/调度转发通道（IEC 104 子站），以 CFGHOST 为通道实例、CFGDIAODU/CFGDIAODUSIG 为转发表：
//   - 启用：CFGHOST.ISUSED 为 0 的不装配，没填按启用。
//   - 端口：同一节点（NODEALIAID）、同板卡（SECTID，为 0 或空时不限板卡）下板内序号 PORTINSECTID
//     等于 MASTERPORTINSECTID 且 PORTUSAGE 为监控口（0，或 NULL）的唯一 CFGCOMMPORT 行。
//     找不到或不唯一时 PARANETPORT 记 -1：本机 ini 的 [CFGHOST.<ID>] 可以给出，否则不启动。
//   - 规约：CFGHOST.PROTOCOLID，没填或为 0 时取端口的 PORTPROTOCOLID。
//   - 公共地址：CFGHOST.SLAVESTATIONID（子站地址），没填或 <= 0 按 1。
//   - 满码值：CFGHOST.FULLSCALE（不大于 0 按 32767）。
//   - 主站白名单：CFGHOST.NETPORTPARAM（逗号分隔，空时不限接入主站 IP）。
//   - 遥控总允许遥信：CFGHOST.FILTERYX（信号 ID）与 FILTERYXSTATE（缺省 1）。
//   - 扩展键：先取挂接端口的 RESINFO，再叠加 CFGHOST.RESINFO（支持 SBFLAG、*ADDRBASE、IEC 104 键）。
//   - 转发点与遥控：同节点、同转发表号（CFGHOST.DDNO）的转发表行（CFGDIAODUSIG），多条 CFGHOST 可共享同一 DDNO；
//     VALIDFLAG 为 0 的不转发；信息体地址取 DDSEQID；遥测死区取 YCRANGE。
// dispatchPortIds 收集对上转发通道占用的 CFGCOMMPORT.PORTID：这些端口不再按采集端口启动。
// 装配中发现的问题（点找不到、类型不明、序号重复、归一化没有满度值）写日志，不中断装载。
ARP_FRONT_IO_EXPORT QVector<PortConfig> dispatchForwardsOf(
    const config::ConfigSnapshot& snapshot, int controlTimeoutMs, QSet<qint64>* dispatchPortIds,
    const QSet<qint64>* dualNetNodeAliaIds = nullptr);

}  // namespace front
}  // namespace arp

#endif
