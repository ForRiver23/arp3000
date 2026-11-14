#include "arp/wf/control_sink.h"

namespace arp {
namespace wf {

ControlSink::~ControlSink() {}

ControlOrder controlOrderOf(const OperationRequest &request, const CheckResult &result) {
    ControlOrder order;
    order.CTRLSIGNALID = request.CTRLSIGNALID;
    order.OPERTYPE = request.OPERTYPE;
    order.wfResult = result.wfResult;
    order.wfRuleId = result.allowed ? 0 : result.RULEID;
    order.operatorName = request.operatorName;
    order.supervisorName = request.supervisorName;
    order.ticketId = request.ticketId;
    order.ticketItem = request.ticketItem;
    return order;
}

}  // namespace wf
}  // namespace arp
