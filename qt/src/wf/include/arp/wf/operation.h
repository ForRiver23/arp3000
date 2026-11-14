#ifndef ARP_WF_OPERATION_H
#define ARP_WF_OPERATION_H

#include "arp/wf/wf_convention.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

// 一次要经五防的操作：单项遥控，或操作票里的一项（预演或执行）。
// 只给 EQUIPID、YXID、CTRLSIGNALID 中的一部分时，用 completeRequest 按配置补齐。
struct OperationRequest {
    qint64 EQUIPID = 0;       // CFGEQUIP.EQUIPID
    qint64 YXID = 0;          // 状态遥信 RTDIGITAL.YXSIGNALID（WFTICKETITEM.YXID）
    qint64 CTRLSIGNALID = 0;  // RTCONTROL.CTRLSIGNALID；人工项为 0
    qint64 OPERTYPE = kOperTypeOpen;
    QString operatorName;    // 操作人
    QString supervisorName;  // 监护人
    bool rehearsal = false;  // 预演（模拟断面上校验），不是真操作
    qint64 ticketId = 0;     // 票内操作：WFTICKET.ID；单项遥控为 0
    qint64 ticketItem = 0;   // 票内操作：WFTICKETITEM.ITEMINDEX；单项遥控为 0
};

// 校验结果从哪里来。
enum class CheckSource {
    NotChecked,    // 未经五防：没有五防，或该遥控 NEEDWFCHECK 为 0
    Rule,          // 一体化五防的规则
    Device,        // 独立五防装置的应答
    Timeout,       // 独立五防装置没有应答
    Disconnected,  // 与独立五防装置的连接断开或没连上
    Config,        // 五防配置有误：方式不认识、规则写错、没有校验器
};

struct CheckResult {
    bool allowed = false;
    qint64 wfResult = WfResultRejected;  // WfResult，随遥控命令交给 scada
    CheckSource source = CheckSource::Config;
    qint64 RULEID = 0;         // 不通过时违反的 CFGWFRULE.RULEID，否则 0
    qint64 WARNINGTYPEID = 0;  // 提示所在的 CFGWFRULEWARNINGTYPE.WARNINGTYPEID
    qint64 WARNINGCODE = 0;    // 规则或装置给的提示编码
    QString message;           // 给运行人员看的结论
    QString detail;  // 给维护人员看的原因（规则写错的具体错误等），可为空

    // 五防不可用、但该遥控设置了 WFINVALIDYK，按设置允许下发：allowed 为真，wfResult
    // 仍是五防不可用。 界面据此显示「五防不可用，按设置允许遥控」，不要显示成「五防校验通过」。
    bool allowedBySetting() const { return allowed && wfResult == WfResultUnavailable; }
};

}  // namespace wf
}  // namespace arp

#endif
