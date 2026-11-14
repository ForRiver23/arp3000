#include "arp/wf/gate.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

Gate::Gate(const WfConfig *config, Checker *inner) : m_config(config), m_inner(inner) {}

void Gate::check(const OperationRequest &original, const StateView &view, Callback done) {
    OperationRequest request = original;
    completeRequest(*m_config, &request);
    CheckResult result;
    const arp::SYSINFOTABLE &sys = m_config->sysInfo();
    const WfMode mode = wfModeOf(sys.ISWFEXIST, sys.WFTYPE);
    if (mode == WfMode::None) {
        result.allowed = true;
        result.wfResult = WfResultNotChecked;
        result.source = CheckSource::NotChecked;
        result.message = tr("本站不经五防");
        done(result);
        return;
    }
    const arp::RTCONTROL *control =
        request.CTRLSIGNALID == 0 ? nullptr : m_config->findControl(request.CTRLSIGNALID);
    if (control != nullptr && controlSkipsWf(control->NEEDWFCHECK, control->WFINVALIDYK)) {
        result.allowed = true;
        result.wfResult = WfResultNotChecked;
        result.source = CheckSource::NotChecked;
        result.message = tr("该操作不经五防");
        done(result);
        return;
    }
    if (mode == WfMode::Unknown || m_inner == nullptr) {
        result.allowed = false;
        result.wfResult = WfResultUnavailable;
        result.source = CheckSource::Config;
        result.message = tr("五防方式设置有误，五防不可用，按不通过处理");
        done(result);
        return;
    }
    m_inner->check(request, view, done);
}

}  // namespace wf
}  // namespace arp
