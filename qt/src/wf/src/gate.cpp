#include "arp/wf/gate.h"

#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

Gate::Gate(const WfConfig *config, Checker *inner) : m_config(config), m_inner(inner) {}

void Gate::check(const OperationRequest &original, const StateView &view, Callback done) {
    OperationRequest request = original;
    completeRequest(*m_config, &request);

    // 1. 挂牌硬闭锁（最高优先级，绝不受 ISWFEXIST / WFLOCK / NEEDWFCHECK / WFINVALIDYK 旁路；
    //    本站人机、操作票与远方调度 IEC 104 遥控均强制生效；仅模拟预演态允许使用预演推演牌集）。
    const SignBlockInfo signBlock =
        (request.rehearsal && request.hasSimulatedSigns)
            ? m_config->checkSignBlockIn(request.EQUIPID, request.CTRLSIGNALID, request.OPERTYPE,
                                         request.simulatedActiveSigns, request.BAYID,
                                         request.SITEID)
            : m_config->checkSignBlock(request.EQUIPID, request.CTRLSIGNALID, request.OPERTYPE,
                                       request.BAYID, request.SITEID);
    if (signBlock.blocked) {
        CheckResult refused;
        refused.allowed = false;
        refused.wfResult = WfResultRejected;
        refused.permit = Permit::Refused;
        refused.source = CheckSource::SafetySign;
        refused.cause = signBlock.reason;
        refused.message = tr("挂牌硬闭锁：%1").arg(signBlock.reason);
        done(refused);
        return;
    }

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

    // 2. 间隔五防闭锁遥信（CFGBAY.BAYWFLOCKYXID）：配了间隔闭锁信号且处于闭锁或状态不明时拒绝。
    const qint64 bayLockYx =
        m_config->bayWfLockYxIdFor(request.EQUIPID, request.CTRLSIGNALID, request.BAYID);
    if (bayLockYx > 0) {
        PointState lockState;
        const bool found = view.readDigital(bayLockYx, &lockState);
        if (!found || !lockState.usable || lockState.value > kBayWfLockActiveThreshold) {
            CheckResult verdict;
            verdict.allowed = false;
            verdict.wfResult = WfResultRejected;
            verdict.source = CheckSource::BayLock;
            verdict.message = (!found || !lockState.usable)
                                  ? tr("间隔五防闭锁信号状态不明（遥信 %1）").arg(bayLockYx)
                                  : tr("本间隔处于五防闭锁状态（遥信 %1）").arg(bayLockYx);
            verdict.cause = verdict.message;
            done(decidePermit(lock, invalidYk, verdict));
            return;
        }
    }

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
