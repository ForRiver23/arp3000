#include "arp/wf/control_sink.h"

namespace arp {
namespace wf {

ControlSink::~ControlSink() {}

ControlOrder controlOrderOf(const OperationRequest &request, const CheckResult &result) {
    ControlOrder order;
    order.CTRLSIGNALID = request.CTRLSIGNALID;
    order.OPERTYPE = request.OPERTYPE;
    order.wfResult = result.wfResult;
    // 违反的规则照实带上：五防闭锁退出时不通过的遥控也会下发。
    order.wfRuleId = result.wfResult == WfResultRejected ? result.RULEID : 0;
    order.operatorName = request.operatorName;
    order.supervisorName = request.supervisorName;
    order.ticketId = request.ticketId;
    order.ticketItem = request.ticketItem;
    return order;
}

}  // namespace wf
}  // namespace arp
