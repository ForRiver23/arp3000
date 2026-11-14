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
    if (control != nullptr && !controlNeedsWf(control->NEEDWFCHECK)) {
        result.allowed = true;
        result.wfResult = WfResultNotChecked;
        result.source = CheckSource::NotChecked;
        result.message = tr("该操作不经五防");
        done(result);
        return;
    }
    const bool allowWhenUnavailable =
        control != nullptr && controlAllowedWhenWfUnavailable(control->WFINVALIDYK);
    if (mode == WfMode::Unknown || m_inner == nullptr) {
        result.allowed = false;
        result.wfResult = WfResultUnavailable;
        result.source = CheckSource::Config;
        if (mode == WfMode::Unknown) {
            result.message = tr("五防方式设置有误，五防不可用，按不通过处理");
        } else if (mode == WfMode::Device) {
            result.message = tr("没有接入五防装置，五防不可用，按不通过处理");
        } else {
            result.message = tr("五防不可用，按不通过处理");
        }
        done(applyUnavailableSetting(allowWhenUnavailable, result));
        return;
    }
    m_inner->check(request, view, [allowWhenUnavailable, done](const CheckResult &inner) {
        done(applyUnavailableSetting(allowWhenUnavailable, inner));
    });
}

CheckResult Gate::applyUnavailableSetting(bool allowWhenUnavailable, CheckResult result) {
    if (result.allowed || result.wfResult != WfResultUnavailable || !allowWhenUnavailable) {
        return result;
    }
    // 不可用的原因（超时、断线、方式有误）留给维护人员看。
    result.allowed = true;
    result.detail = result.message;
    switch (result.source) {
        case CheckSource::Timeout:
            result.message = tr("五防装置没有应答，五防不可用，按设置允许遥控");
            break;
        case CheckSource::Disconnected:
            result.message = tr("五防装置没有连上或连接中断，五防不可用，按设置允许遥控");
            break;
        default:
            result.message = tr("五防不可用，按设置允许遥控");
            break;
    }
    return result;
}

}  // namespace wf
}  // namespace arp
