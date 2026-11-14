#ifndef ARP_FRONT_DISPATCH_FORWARD_CONFIG_H
#define ARP_FRONT_DISPATCH_FORWARD_CONFIG_H

#include "arp/front/port_config.h"

#include <QtCore/QSet>
#include <QtCore/QVector>

namespace arp {
namespace config {
struct ConfigSnapshot;
}  // namespace config

namespace front {

// 按配置快照装配调度转发通道（IEC 104 子站），每个启用的调度通道（CFGDIAODU 一行）一条：
//   - 启用：ISUSED 为 0 的不装配，没填按启用。
//   - 端口：同一节点（NODEALIAID）下板卡别名为 SECTALIAID 的板卡（CFGSECTION）里，
//     板内序号 PORTINSECTID 等于 SLAVEPORTINSECTID 的端口（CFGCOMMPORT）；
//     SECTALIAID 没填时只按节点和板内序号找。
//     找不到或不唯一时 PARANETPORT 记 -1：本机 ini 的 [CFGDIAODU.<DIAODUID>] 可以给出，否则不启动。
//   - 规约：PROTOCOLID，没填时取端口的 PORTPROTOCOLID。
//   - 公共地址：SLAVESTATIONID（子站地址），没填按 1。
//   - 转发点与遥控：同节点、同调度编号（DDNO）的转发表行（CFGDIAODUSIG），VALIDFLAG 为 0 的不转发；
//     信息体地址取 DDSEQID；实时库里的点按 SIGTYPE 与 (UNITID, CHANNELID) 找，遥测的上送形式与比例
//     按 SIGSUBTYPE、YCSCOPE、YCDDSCOPEMODEL、SCALE 定，取值约定见 dispatch_convention.h。
// dispatchPortIds 收集调度通道占用的 CFGCOMMPORT.PORTID：这些端口不再按采集端口启动。
// 装配中发现的问题（点找不到、类型不明、序号重复、归一化没有满度值）写日志，不中断装载。
QVector<PortConfig> dispatchForwardsOf(const config::ConfigSnapshot& snapshot, int controlTimeoutMs,
                                       QSet<qint64>* dispatchPortIds);

}  // namespace front
}  // namespace arp

#endif
