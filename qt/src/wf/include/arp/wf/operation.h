#ifndef ARP_WF_OPERATION_H
#define ARP_WF_OPERATION_H

#include "arp/wf/wf_convention.h"
#include "arp/operate/sign_types.h"

#include <QList>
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
    qint64 BAYID = 0;         // CFGBAY.BAYID（无 EQUIPID 的 ARPSET 等用于间隔挂牌与 BAYWFLOCKYXID）
    qint64 SITEID = 0;        // CFGSITE.SITEID（无 EQUIPID/BAYID 时用于全站级挂牌）
    qint64 OPERTYPE = kOperTypeOpen;
    QString operatorName;    // 操作人
    QString supervisorName;  // 监护人
    bool rehearsal = false;  // 预演（模拟断面上校验），不是真操作
    qint64 ticketId = 0;     // 票内操作：WFTICKET.ID；单项遥控为 0
    qint64 ticketItem = 0;   // 票内操作：WFTICKETITEM.ITEMINDEX；单项遥控为 0
    // 仅当 rehearsal == true 时生效：模拟预演过程中经挂/摘牌票项推演后的在挂牌集合；
    // 真实操作（rehearsal == false）严禁使用该字段，始终以实时库/配置库真实挂牌为准。
    bool hasSimulatedSigns = false;
    QList<arp::HISSIGNDATA> simulatedActiveSigns;
};

// 校验结果从哪里来。
enum class CheckSource {
    NotChecked,    // 未经五防：没有五防，或该遥控 NEEDWFCHECK 为 0
    Rule,          // 一体化五防的规则
    Device,        // 独立五防装置的应答
    Timeout,       // 独立五防装置没有应答
    Disconnected,  // 与独立五防装置的连接断开或没连上
    Config,        // 五防配置有误：方式不认识、规则写错、没有校验器
    SafetySign,    // 挂牌硬闭锁（CFGSIGNMODEL + HISSIGNDATA），不可旁路
    BayLock,       // 间隔五防闭锁遥信（CFGBAY.BAYWFLOCKYXID）
    Topology,      // 一次电气拓扑防误（带电/接地岛/等电位旁通判据）
};

// 一次校验的结果。各校验器（一体化、独立装置）给的是校验结论：allowed 即 wfResult 为通过，message
// 与 cause 都是原因。经五防入口（Gate，或直接调 decidePermit）后是给界面、前置用的结论：
//  wfResult  五防结果，照实随命令下发；
//  allowed   是否允许下发（按 wf_convention.h 的统一规则：查不查、五防闭锁、WFINVALIDYK）；
//  permit    允许或不允许的缘由；
//  message
//  给运行人员的完整提示（如「五防不通过（……），五防闭锁已退出，仍允许下发」），界面直接显示； cause
//  五防结论的原因（规则提示、装置的原因），通过或不查时为空； detail
//  给维护人员看的原因（规则写错的具体错误等）。
struct CheckResult {
    bool allowed = false;
    qint64 wfResult = WfResultRejected;  // WfResult，随遥控命令交给 scada
    Permit permit = Permit::Refused;
    CheckSource source = CheckSource::Config;
    qint64 RULEID = 0;         // 不通过时违反的 CFGWFRULE.RULEID，否则 0
    qint64 WARNINGTYPEID = 0;  // 提示所在的 CFGWFRULEWARNINGTYPE.WARNINGTYPEID
    qint64 WARNINGCODE = 0;    // 规则或装置给的提示编码
    QString message;
    QString cause;
    QString detail;
};

}  // namespace wf
}  // namespace arp

#endif
