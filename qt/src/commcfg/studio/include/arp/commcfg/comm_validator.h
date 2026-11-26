#ifndef ARP_COMMCFG_COMM_VALIDATOR_H
#define ARP_COMMCFG_COMM_VALIDATOR_H

#include "arp/commcfg/studio_export.h"

#include "arp/studio/studio_validator.h"

#include <QString>
#include <QVector>

namespace arp {
namespace studio {
class StudioStore;
}  // namespace studio

namespace commcfg {

struct CommRepairReport {
    int channelIdRepaired = 0;
    int namesRefreshed = 0;
    int dispatchCountsUpdated = 0;

    int totalUpdated() const {
        return channelIdRepaired + namesRefreshed + dispatchCountsUpdated;
    }
};

/*
 * 通讯配置静态校验（7 大类规则）：
 * 1. COMM.TOPO       板卡归属有效通讯节点、单逻辑节点板卡 <= 2 且 SEQINNODE 不重复、端口归属板卡与板内序号唯一
 * 2. COMM.PORT       PORTTYPE (1=CAN/2..5=COM/6=ETH)、PORTUSAGE (0=监控/1=采集)、规约目录与分段、串口/CAN/网口参数合法性
 * 3. COMM.REDUNDANT  主从备用口（SLAVEPORTINSECTID）同板、已开放、同用途同规约、无自指/环路、严格一对一
 * 4. COMM.ADDR       同采集口装置 COMMADDR 唯一（主备同 UNITLOGICID 允许共享）
 * 5. COMM.FLOAT_IP   启用漂移 IP（IFUSEFLOATIP=1）时 A/B 网地址非空且一致
 * 6. COMM.UPSTREAM   对上通道 CFGHOST → CFGDIAODU / CFGDIAODUSIG 闭环（端口用途、DDNO、IP 白名单、FILTERYX、YCRANGE、点号与名称）
 * 7. COMM.CALC       转发表头统计列（NUMYC_A/NUMYX_SP/NUMYX_DP）与实际 CFGDIAODUSIG 数量一致性
 */
ARP_COMMCFG_STUDIO_EXPORT QVector<arp::studio::ValidationIssue> validateCommConfig(const arp::studio::StudioStore *store);

/*
 * 通讯配置自动纠偏：
 * - 当 CFGDIAODUSIG 的 (UNITID, CHANNELID) 发生漂移时，按 (UNITID, MMSVARNAME) 或 (UNITID, CHANNELNAME)
 *   自动修正为点表最新的 SEQINNODE / CLOSESEQINNODE；
 * - 同步刷新改名后的 CFGDIAODUSIG.UNITNAME / CHANNELNAME；
 * - 同步刷新 CFGDIAODU 统计列（NUMYC_A / NUMYX_SP / NUMYX_DP）。
 * 仅对发生变化的记录写回，保证幂等。
 */
ARP_COMMCFG_STUDIO_EXPORT bool repairCommConfig(arp::studio::StudioStore *store, CommRepairReport *report = nullptr,
                      QString *error = nullptr);

}  // namespace commcfg
}  // namespace arp

#endif
