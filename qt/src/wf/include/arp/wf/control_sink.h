#ifndef ARP_WF_CONTROL_SINK_H
#define ARP_WF_CONTROL_SINK_H

#include "arp/wf/export.h"

#include "arp/wf/operation.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

// 一个要下发的遥控，带五防结果和人员、票号（设计稿第四节，给 scada 的命令要带的字段）。
// 本库不直接写实时库或 scada：遥控项由 ControlSink 交给调用方，调用方写命令队列。
struct ControlOrder {
    qint64 CTRLSIGNALID = 0;
    qint64 OPERTYPE = kOperTypeOpen;
    qint64 wfResult = WfResultNotChecked;  // WfResult
    qint64 wfRuleId = 0;                   // 不通过时违反的 CFGWFRULE.RULEID，否则 0
    QString operatorName;                  // 写 HTOPERATIONLOG.OPERATORNAME
    QString supervisorName;                // 写 HTOPERATIONLOG.SUPERVISORNAME
    qint64 ticketId = 0;                   // 票内遥控：WFTICKET.ID；单项遥控为 0
    qint64 ticketItem = 0;  // 票内遥控：WFTICKETITEM.ITEMINDEX；单项遥控为 0
};

// 按请求和五防结果填命令。
ARP_WF_EXPORT ControlOrder controlOrderOf(const OperationRequest &request, const CheckResult &result);

// 遥控出口（调用方实现）。下发后遥控结果（成功、失败、超时）由调用方取到后交回
// TicketRunner::controlFinished。
class ARP_WF_EXPORT ControlSink {
public:
    ControlSink() = default;
    virtual ~ControlSink();

    ControlSink(const ControlSink &) = delete;
    ControlSink &operator=(const ControlSink &) = delete;

    // 没能下发（队列满、未附着实时库等）返回假，error 是给运行人员看的原因。
    virtual bool sendControl(const ControlOrder &order, QString *error) = 0;

    // 取消当前正在等待回执的遥控（如操作人停止操作票或等结果超时）：实现方应立即停止后续自动执行，
    // 若已发出预置选择（Select）则补发撤销（Cancel）以释放悬空预置。
    virtual void cancelControl() {}
};

}  // namespace wf
}  // namespace arp

#endif
