#ifndef ARP_WF_CHECKER_H
#define ARP_WF_CHECKER_H

#include "arp/wf/export.h"

#include "arp/wf/operation.h"

#include <functional>

namespace arp {
namespace wf {

class StateView;
class WfConfig;

// 五防校验器。结果经回调交回：
//  - 一体化五防（IntegratedChecker）在 check 里同步回调；
//  - 独立五防装置（DeviceChecker）在应答、超时或断线时回调（在事件循环里），没连上时在 check
//    里同步回调。
// 调用方不要假定回调一定在 check 返回之后。view 只在回调之前使用，调用方要让它活到回调。
class ARP_WF_EXPORT Checker {
public:
    typedef std::function<void(const CheckResult &)> Callback;

    Checker() = default;
    virtual ~Checker();

    Checker(const Checker &) = delete;
    Checker &operator=(const Checker &) = delete;

    virtual void check(const OperationRequest &request, const StateView &view, Callback done) = 0;
};

// 按配置补齐请求里的设备、状态遥信、遥控（只补为 0 的项）：
//  CTRLSIGNALID → RTCONTROL.EQUIPID；YXID → RTDIGITAL.EQUIPID；EQUIPID → CFGEQUIP.STATEYXID。
ARP_WF_EXPORT void completeRequest(const WfConfig &config, OperationRequest *request);

}  // namespace wf
}  // namespace arp

#endif
