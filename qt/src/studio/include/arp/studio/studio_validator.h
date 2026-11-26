#ifndef ARP_STUDIO_STUDIO_VALIDATOR_H
#define ARP_STUDIO_STUDIO_VALIDATOR_H

#include "arp/studio/export.h"

#include "arp/studio/message_log.h"
#include "arp/studio/seq_in_node.h"

#include <QString>
#include <QVector>

namespace arp {
namespace studio {

class StudioContext;
class StudioStore;

/* 结构化配置校验条目：pageKey + objectKey 直接对接 StudioWindow::activateMessage 双击跳转定位。 */
struct ValidationIssue {
    MessageLevel level = MessageLevel::Error;
    QString ruleId;
    QString module;
    QString text;
    QString pageKey;
    QString objectKey;
};

struct DatabaseRepairReport {
    SeqInNodeReport seqInNode;
    int synced61850Units = 0;
};

/*
 * 全库配置静态校验（9 大类规则）：
 * 1. DB.FK          悬空外键（厂站/间隔/设备/装置/模板/字典/关联遥控/遥设）
 * 2. DB.DUP_NAME    同级重名（厂站、同站间隔/装置、同间隔一次设备与五遥信号）
 * 3. DB.CH_CONFLICT 同装置 (CPUADR, POINTID) 采集通道重复占用
 * 4. DB.UNIT_NET    装置 IP/端口冲突、无效 IPv4、同端口 COMMADDR 冲突
 * 5. DB.TWIN_UNIT   主备双机（同 NODEALIAID + UNITLOGICID）模板/逻辑名一致性与非双机逻辑名冲突
 * 6. DB.SN_UNIQUE   CFGEQUIP.WFEQUIPSN 与 RTANALOG.YCSN 跨表全局唯一
 * 7. DB.SIGNAL_RULE 信号位掩码（PROPERTY 互斥、ALARMAVAILBLE 5 位、ALARMFLAG 4 位）、限值递增与死区不重叠、延时/计次互斥
 * 8. DB.61850       61850 装置 IEDNAME 长度、点表 MMSVARNAME 前缀及 VARASSOC/SOEASSOC 完备性
 * 9. DB.CALC_REF    计算量/特殊合成/历史存储引用完整性
 */
ARP_STUDIO_CORE_EXPORT QVector<ValidationIssue> validateDatabaseConfig(const StudioStore *store);

/* 批量自修复数据库派生数据：重算全部节点 SEQINNODE，并重建所有 61850 装置的 VARASSOC/SOEASSOC。 */
ARP_STUDIO_CORE_EXPORT bool repairDatabaseConfig(StudioStore *store, DatabaseRepairReport *report = nullptr,
                          QString *error = nullptr);

/* 将校验结果写入信息输出模型；无问题时输出一条通过提示。返回错误（Error 级）条数。 */
ARP_STUDIO_CORE_EXPORT int reportValidationIssues(StudioContext *context, const QString &module,
                           const QVector<ValidationIssue> &issues,
                           const QString &passText = QString());

}  // namespace studio
}  // namespace arp

#endif
