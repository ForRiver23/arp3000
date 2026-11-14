#include "arp/wf/gate.h"

#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

Gate::Gate(const WfConfig *config, Checker *inner) : m_config(config), m_inner(inner) {}

void Gate::check(const OperationRequest &original, const StateView &view, Callback done) {
    OperationRequest request = original;
    completeRequest(*m_config, &request);
    const arp::SYSINFOTABLE &sys = m_config->sysInfo();
    const arp::RTCONTROL *control =
        request.CTRLSIGNALID == 0 ? nullptr : m_config->findControl(request.CTRLSIGNALID);
    // 没有遥控的操作（票里的人工项）只看 ISWFEXIST。
    const qint64 needCheck = control == nullptr ? 1 : control->NEEDWFCHECK;
    if (controlSkipsWf(sys.ISWFEXIST, needCheck)) {
        CheckResult result;
        result.allowed = true;
        result.wfResult = WfResultNotChecked;
        result.permit = Permit::NotChecked;
        result.source = CheckSource::NotChecked;
        result.message = sys.ISWFEXIST == 0 ? tr("本站不经五防") : tr("该操作不经五防");
        done(result);
        return;
    }
    const qint64 lock = sys.WFLOCK;
    const qint64 invalidYk = control == nullptr ? 0 : control->WFINVALIDYK;
    const WfMode mode = wfModeOf(sys.ISWFEXIST, sys.WFTYPE);
    if (mode == WfMode::Unknown || m_inner == nullptr) {
        CheckResult verdict;
        verdict.allowed = false;
        verdict.wfResult = WfResultUnavailable;
        verdict.source = CheckSource::Config;
        if (mode == WfMode::Unknown) {
            verdict.message = tr("五防方式设置有误");
        } else if (mode == WfMode::Device) {
            verdict.message = tr("没有接入五防装置");
        } else {
            verdict.message = tr("没有五防校验器");
        }
        verdict.cause = verdict.message;
        done(decidePermit(lock, invalidYk, verdict));
        return;
    }
    m_inner->check(request, view, [lock, invalidYk, done](const CheckResult &verdict) {
        done(decidePermit(lock, invalidYk, verdict));
    });
}

CheckResult decidePermit(qint64 WFLOCK, qint64 WFINVALIDYK, const CheckResult &verdict) {
    CheckResult result = verdict;
    if (result.wfResult == WfResultPassed) {
        result.cause.clear();
    } else if (result.cause.isEmpty()) {
        result.cause = result.message;
    }
    result.permit = permitOf(WFLOCK, WFINVALIDYK, result.wfResult);
    result.allowed = permitAllows(result.permit);
    const bool unavailable = result.wfResult == WfResultUnavailable;
    switch (result.permit) {
        case Permit::Passed:
            if (result.message.isEmpty()) {
                result.message = QCoreApplication::translate("arp::wf::Gate", "五防校验通过");
            }
            break;
        case Permit::BySetting:
            result.message =
                QCoreApplication::translate("arp::wf::Gate", "五防不可用（%1），按设置允许遥控")
                    .arg(result.cause);
            break;
        case Permit::LockReleased:
            result.message =
                unavailable ? QCoreApplication::translate(
                                  "arp::wf::Gate", "五防不可用（%1），五防闭锁已退出，仍允许下发")
                                  .arg(result.cause)
                            : QCoreApplication::translate(
                                  "arp::wf::Gate", "五防不通过（%1），五防闭锁已退出，仍允许下发")
                                  .arg(result.cause);
            break;
        case Permit::Refused:
            result.message = unavailable
                                 ? QCoreApplication::translate("arp::wf::Gate", "五防不可用：%1")
                                       .arg(result.cause)
                                 : QCoreApplication::translate("arp::wf::Gate", "五防不通过：%1")
                                       .arg(result.cause);
            break;
        case Permit::NotChecked:
            break;
    }
    return result;
}

}  // namespace wf
}  // namespace arp
