#ifndef ARP_WF_WF_CONVENTION_H
#define ARP_WF_WF_CONVENTION_H

#include "arp/wf/export.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

// 五防的取值约定，集中在这一处。
//
// 用户决定（2026-11-14）：五防资料暂时拿不到，先用模拟五防装置和合成规则做框架。导出只有建表语句、
// 没有行数据，下面除注明有证据的以外都是本仓库暂定的，每一项都待现场确认；确认后只改这里
// （README「暂定取值」逐项列出）。

// ---- 方式选择 ----

// SYSINFOTABLE.ISWFEXIST：0 不经五防（遥控照旧，命令里记「未经五防」），非 0 有五防。待现场确认。
// SYSINFOTABLE.WFTYPE：五防方式。待现场确认。
const qint64 kWfTypeIntegrated = 1;  // 一体化五防：本系统按 CFGWFRULE 的规则校验
const qint64 kWfTypeDevice = 2;      // 独立五防装置：向五防机请求允许或禁止

// Unknown：有五防但 WFTYPE 不认识。校验一律按「五防不可用」不通过，不放过。
enum class WfMode { None, Integrated, Device, Unknown };

ARP_WF_EXPORT WfMode wfModeOf(qint64 ISWFEXIST, qint64 WFTYPE);

// ---- 遥控与五防：查不查、是否允许下发 ----
//
// 统一规则（用户 2026-11-14 定，客户端、前置的调度遥控、scada 三处一致；
// scada 一侧由性能分道按同一规则改）：
//  1. 要校验的遥控 = SYSINFOTABLE.ISWFEXIST 非 0 且 RTCONTROL.NEEDWFCHECK 非 0
//     （票里的人工项没有遥控，只看 ISWFEXIST）。其余不查，wfResult 为 0（未经五防），允许下发。
//  2. 要校验的照常校验，得出 wfResult：1 通过、2 不通过、3 五防不可用（五防机超时、断线、没连上，
//     五防方式设置有误，独立装置方式下没有接入五防装置）。
//  3. 是否允许下发看五防闭锁 SYSINFOTABLE.WFLOCK（总开关）：
//     - 投入（非 0）：1 允许；3 且该遥控 RTCONTROL.WFINVALIDYK 非 0 按设置允许
//       （提示「五防不可用……按设置允许遥控」）；其余（2，3 且 WFINVALIDYK 为 0）不允许。
//     - 退出（0）：一律允许下发，wfResult 照实填，提示照实给
//       （「五防不通过……五防闭锁已退出，仍允许下发」）。
//  4. 允许下发的遥控命令照实带 wfResult（rtdb 命令记录的 wfResult），scada 按同一规则再判一次。

// 不查五防：ISWFEXIST 为 0，或该遥控 NEEDWFCHECK 为 0。
ARP_WF_EXPORT bool controlSkipsWf(qint64 ISWFEXIST, qint64 NEEDWFCHECK);

// 五防闭锁投入：SYSINFOTABLE.WFLOCK 非 0。
ARP_WF_EXPORT bool wfLockOn(qint64 WFLOCK);

// RTCONTROL.WFINVALIDYK 非 0：闭锁投入时，五防不可用仍允许该遥控（用户 2026-11-14 确认；
// 与 arp_model 的字段注释、scada 的 rejectReason 一致）。平时照样要五防通过。
ARP_WF_EXPORT bool controlAllowedWhenWfUnavailable(qint64 WFINVALIDYK);

// 是否允许下发及其缘由。
enum class Permit {
    NotChecked,    // 不查五防（第 1 条）：允许
    Passed,        // 五防通过：允许
    BySetting,     // 闭锁投入、五防不可用、WFINVALIDYK 非 0：按设置允许
    LockReleased,  // 五防闭锁退出、五防没通过：仍允许
    Refused,       // 闭锁投入，不通过或不可用（WFINVALIDYK 为 0）：不允许
};

// 一个要校验的遥控（第 2、3 条）：按闭锁、WFINVALIDYK 和 wfResult 定是否允许下发。
// wfResult 不是 1、2、3（如要校验却没有结果）时按不通过处理。
ARP_WF_EXPORT Permit permitOf(qint64 WFLOCK, qint64 WFINVALIDYK, qint64 wfResult);
ARP_WF_EXPORT bool permitAllows(Permit permit);

// ---- 命令里的五防结果 ----

// 遥控命令带的五防结果（设计稿第四节 wfResult），进程间按整数传给 scada。
enum WfResult {
    WfResultNotChecked = 0,   // 未经五防：没有五防（ISWFEXIST 为 0），或该遥控 NEEDWFCHECK 为 0
    WfResultPassed = 1,       // 通过
    WfResultRejected = 2,     // 不通过：违反规则、装置禁止、规则写错
    WfResultUnavailable = 3,  // 五防不可用：装置超时、断线、没连上，方式设置有误
};

// ---- 操作类型 ----

// OPERTYPE（WFTICKETITEM、CFGWFDEFAULTOPERTERM、遥控命令）：与 scada records.h 的 oper_type 一致
// （Trip = 0、Close = 1）。五防表里的 OPERTYPE 取值待现场确认。
const qint64 kOperTypeOpen = 0;
const qint64 kOperTypeClose = 1;

// 操作完成后状态遥信的值：分为 0、合为 1（scada records.h 的 yx_value）。其他 OPERTYPE 没有目标值，
// 返回假。
ARP_WF_EXPORT bool targetPositionOf(qint64 OPERTYPE, double *value);

// ---- 规则 ----

// CFGWFRULE.VALID：非 0 为有效。
ARP_WF_EXPORT bool ruleValid(qint64 VALID);

// CFGWFRULE.RULETYPE：规则管哪种操作。暂定与 OPERTYPE 同值（0 分闸条件、1 合闸条件），待现场确认。
ARP_WF_EXPORT qint64 ruleTypeOf(qint64 OPERTYPE);

// 一次操作要校验的规则（待现场确认）：
//  - RTCONTROL.TRIPRULEID（分）、CLOSERULEID（合）大于 0 时，指向 CFGWFRULE.RULEID；
//  - CFGWFRULE.WFEQUIPSN 等于设备 CFGEQUIP.WFEQUIPSN（CFGEQUIP 有这一列，是对应关系的证据），
//    且 RULETYPE 对应本操作的规则。
// 两路合并、按 CFGWFRULE.ID 去重，按 RULEID 升序逐条校验。CFGWFRULE.SITEID 暂不参与匹配（按单站）。
// 设备没有任何有效规则时允许（不受五防约束）。
const bool kAllowWhenNoRule = true;

// 规则表达式（CFGWFRULE.WFEXP）的结果。原 NS3000 写法未知，先按 Lua 写，经 RuleTranslator 转换：
//   大于 0（或真）满足；
//   0（或假）不满足，提示用缺省的「不满足五防规则」；
//   负数 -c 不满足，提示取 CFGWFRULEWARNINGTYPE.WARNINGCODE 等于 c 的那一行（WARNINGINFO）；
//   缺数（点不在断面、品质不可用）状态不明，按不满足；算不出（写错、超时）按规则有误，不满足。
// 规则里可用 NEED(条件, 提示编码) 和 ALL(...)，见 rule_evaluator.h。

// ---- 独立五防装置链路 ----

// 链路参数取哪里：SYSINFOTABLE 的 WFCOMMNO、WFBAUDRATE、WFDATABIT、WFSTOPBIT、WFPARITYBIT（串口），
// 还是 WFHOSTCFG（串口或网口 IP_A、IP_B、WFHOSTPORT）。两条都实现，用哪条待现场确认。
enum class DeviceLinkSource { SysInfoSerial, HostConfig };
const DeviceLinkSource kDeviceLinkSource = DeviceLinkSource::SysInfoSerial;

// WFHOSTCFG.COMMTYPE：0 串口、1 网口。WFHOSTCFG.ISWFHOSTEXIST 非 0 这一行有效。待现场确认。
const qint64 kHostCommSerial = 0;
const qint64 kHostCommNet = 1;

// 校验位 SYSINFOTABLE.WFPARITYBIT、WFHOSTCFG.PARITY：按 CFGCOMMPORT.PARAASYNCHECKBIT 的取法
// （0 无、1 奇、2 偶）。待现场确认。
// 串口号到系统设备名：Windows 为 COMn；其他平台为 ttyS(n-1)。WFHOSTCFG.COMNAME 非空时用它。
// 待现场确认。
ARP_WF_EXPORT QString serialDeviceNameOf(qint64 comNo);

// 等五防装置应答的时间。原系统的取值未知，暂定 5 秒。
const int kDeviceAnswerTimeoutMs = 5000;

// ---- 操作票 ----

// WFTICKET.NODETYPE：票树的节点类型，0 目录、1 票。待现场确认。
const qint64 kNodeTypeDirectory = 0;
const qint64 kNodeTypeTicket = 1;

// WFTICKET.TICKETTYPE。待现场确认。
const qint64 kTicketTypeOperation = 1;  // 操作票：开出来要预演、执行的票
const qint64 kTicketTypeTypical = 2;    // 典型票
const qint64 kTicketTypePresaved = 3;   // 预存票
const qint64 kTicketTypeTempSaved = 4;  // 暂存票

// WFTICKET.OPERRESULT：票的状态。待现场确认。
const qint64 kTicketResultDraft = 0;           // 已开票（或改过票项，要重新预演/审核）
const qint64 kTicketResultRehearsed = 1;       // 预演通过（无需审核时可直接执行）
const qint64 kTicketResultExecuting = 2;       // 执行中
const qint64 kTicketResultCompleted = 3;       // 已完成（已归档）
const qint64 kTicketResultAborted = 4;         // 已中止（已归档）
const qint64 kTicketResultPendingReview = 5;   // 待审核（已提交值长/审核人复核）
const qint64 kTicketResultApproved = 6;        // 已审核批准（若要求预演，须再通过模拟预演）
const qint64 kTicketResultReadyToExecute = 7;  // 已审核且预演通过，具备执行条件

// WFTICKETITEM.EXECUTETYPE：票项的执行方式。待现场确认。
const qint64 kExecuteTypeControl = 1;     // 遥控项：经五防校验后下发遥控
const qint64 kExecuteTypeManual = 2;      // 人工项：现场操作，操作人确认
const qint64 kExecuteTypePrompt = 3;      // 提示项：只提示，操作人确认
const qint64 kExecuteTypeCheck = 4;       // 检查项：核对状态遥信在目标位置
const qint64 kExecuteTypePlaceSign = 5;   // 挂牌项：自动在设备挂指定模板标示牌（OPERTYPE=MODELID）
const qint64 kExecuteTypeRemoveSign = 6;  // 摘牌项：自动摘除设备在挂标示牌（OPERTYPE=MODELID，0 为全部）

// WFTICKETITEM.OPERRESULT：票项的执行结果。待现场确认。
const qint64 kItemResultNone = 0;    // 未执行
const qint64 kItemResultDone = 1;    // 已执行
const qint64 kItemResultFailed = 2;  // 失败（票在这一项停下）

// WFEXECUTETICKET.EXECUTERESULT、WFHISTORYTICKET.EXECUTERESULT。待现场确认。
const qint64 kExecuteResultRunning = 0;
const qint64 kExecuteResultCompleted = 1;
const qint64 kExecuteResultAborted = 2;

// WFEXECUTETICKET.EXECUTEMODE：0 逐项（每一项由操作人发起），1 连续（遥控项、
// 检查项通过后自动下一项，
// 人工项、提示项仍等确认）。待现场确认。
const qint64 kExecuteModeStep = 0;
const qint64 kExecuteModeContinuous = 1;
const qint64 kExecuteModeKey = 2;  // 下装至电脑钥匙现场执行

// CREATETICKETMODE：开票方式。待现场确认。
const qint64 kCreateModeDiagram = 1;   // 在主接线图上点设备开票
const qint64 kCreateModeTypical = 2;   // 从典型票复制
const qint64 kCreateModePresaved = 3;  // 从预存票复制
const qint64 kCreateModeManual = 4;    // 手工编辑

// 票项存放：典型、预存、暂存、执行、历史五张票头表的 TICKETITEMFILEID 指向的文件格式与存放表未知，
// 确认前票项一律存 WFTICKETITEM（按 TICKETID 关联 WFTICKET.ID），TICKETITEMFILEID 不填；
// WFEXECUTETICKET.ID、WFHISTORYTICKET.ID 与 WFTICKET.ID 同值。

// 编号 CFGWFTICKETTEMPLATEPARA：取 ID 最小的一行。TICKETNO 是上一次用过的号，开始执行时加 1 写回；
// 显示为 PREFIXOFTICKETNO（支持 {YYYY}、{MM}、{YYYYMM} 替换）加上补零到 TICKETNOLENGTH 位的号。
// CFGWFTICKETTEMPLATEPARA.TICKETNOGROWMODE（票号递增方式，待现场确认）：
const qint64 kTicketNoGrowContinuous = 0;  // 一直递增（不清零）
const qint64 kTicketNoGrowMonthly = 1;     // 按月清零（跨自然月自动从 1 重编）
const qint64 kTicketNoGrowYearly = 2;      // 按年清零（跨自然年自动从 1 重编）

// 术语里设备名的写法：{EQUIPNAME} 换成 CFGEQUIP.EQUIPNAME。原系统术语的占位写法待现场确认。
const char kTermEquipNameToken[] = "{EQUIPNAME}";

// CFGWFLINKDEFINE.OPERINSERTBEFORE、OPERINSERTAFTER：插在操作项前、后的票项文字，多项以「;」或「；
// 」
// 分隔，每一项是人工项。格式待现场确认。

// WFTICKETITEM.OPERTERM、WFTICKET.NAME 的列宽（字节）。写库前按 UTF-8 字节截断，不截断半个字。
const int kOperTermBytes = 50;
const int kTicketNameBytes = 50;

// CFGWFSYSPARAM：取 ID 最小的一行。
//  - ISNEEDREHEARSEBEFOREEXE 非 0：未预演通过的票不能执行；库里没有这一行时也要求预演（从严）。
//  - WFINITIALSTATE：0 模拟断面取实时断面。其他取值的含义待现场确认，暂同 0 处理。
const bool kRehearsalRequiredWithoutParam = true;

// 遥控项下发后等遥控结果的时间（scada 自己按 SYSINFOTABLE.OPERTIMEOUT 判超时，这里是兜底），
// 以及遥控成功后等状态遥信变到目标位置的时间。原系统的取值未知，暂定 30 秒、15 秒。
const int kControlResultTimeoutMs = 30000;
const int kPositionTimeoutMs = 15000;

// ---- 挂牌硬闭锁与间隔五防闭锁 ----
//
// 安全红线（用户 2026-11-29 确认：挂牌后对本站人机、操作票、远方调度 IEC 104 遥控同样强制硬闭锁）：
//  - 挂牌硬闭锁优先级高于普通五防校验，不受 SYSINFOTABLE.ISWFEXIST / WFLOCK、RTCONTROL.NEEDWFCHECK /
//    WFINVALIDYK 旁路；只有撤销（Cancel）允许放行以释放悬空的选择。
//  - 同设备多牌叠加：全部在线未摘牌（HISSIGNDATA.SIGNONLINE 非 0 且 OVERTIME 为空）的闭锁标志牌同时生效，
//    必须全部摘牌后才解除闭锁。
//  - 下列列取值暂定，待现场确认只改此处。

// CFGSIGNMODEL.BANTYPE（禁止类型，枚举与位掩码口径一致）：
//   0 仅提示/警示牌（不闭锁遥控）；
//   1 禁止合闸（拦合闸及设点）；
//   2 禁止分闸（拦分闸）；
//   3 禁止分合闸/禁止操作（拦一切遥控/遥调/设点/急停）。
// 其余未识别非零值按从严原则一律禁止操作。
const qint64 kSignBanNone = 0;
const qint64 kSignBanClose = 1;
const qint64 kSignBanOpen = 2;
const qint64 kSignBanAll = 3;

// CFGSIGNMODEL.BANOBJECT（禁止作用范围）：
//   0 本设备（HISSIGNDATA.EQUIPID）；
//   1 所属间隔内全部设备（CFGEQUIP.BAYID）；
//   2 所属厂站内全部设备（CFGBAY.SITEID）。
const qint64 kSignBanObjectEquip = 0;
const qint64 kSignBanObjectBay = 1;
const qint64 kSignBanObjectSite = 2;

// HISSIGNDATA.CREATEPERSON / OVERPERSON、SIGNDATA.TEXTNAME / PICNAME 的列宽（VARCHAR2(80)）。
const int kSignTextBytes = 80;

// CFGBAY.BAYWFLOCKYXID：大于 0 时指向本间隔的五防闭锁遥信，值非 0（合位=1）或品质不可用时闭锁本间隔操作。
const double kBayWfLockActiveThreshold = 0.5;

// 某挂牌的 BANTYPE 是否禁止本次 OPERTYPE（kOperTypeOpen / kOperTypeClose / 其他）。
ARP_WF_EXPORT bool signBansOperation(qint64 BANTYPE, qint64 OPERTYPE);
// BANTYPE 对应的中文闭锁提示（用于界面、日志、操作记录）。
ARP_WF_EXPORT QString signBanText(qint64 BANTYPE);

// 按 UTF-8 字节截断文字，不截断半个字。
ARP_WF_EXPORT QString fitUtf8(const QString &text, int maxBytes);

}  // namespace wf
}  // namespace arp

#endif
