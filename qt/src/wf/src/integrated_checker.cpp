#include "arp/wf/integrated_checker.h"

#include "arp/wf/rule_evaluator.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace wf {

IntegratedChecker::IntegratedChecker(const WfConfig *config, RuleEvaluator *evaluator)
    : m_config(config), m_evaluator(evaluator) {}

void IntegratedChecker::check(const OperationRequest &request, const StateView &view,
                              Callback done) {
    done(checkNow(request, view));
}

CheckResult IntegratedChecker::checkNow(const OperationRequest &original, const StateView &view) {
    OperationRequest request = original;
    completeRequest(*m_config, &request);

    CheckResult result;
    result.source = CheckSource::Rule;
    const QList<const arp::CFGWFRULE *> rules =
        m_config->rulesFor(request.EQUIPID, request.CTRLSIGNALID, request.OPERTYPE);
    if (rules.isEmpty()) {
        result.allowed = kAllowWhenNoRule;
        result.wfResult = kAllowWhenNoRule ? WfResultPassed : WfResultRejected;
        result.message = kAllowWhenNoRule ? tr("该设备没有五防规则约束，五防校验通过")
                                          : tr("该设备没有五防规则");
        result.cause = kAllowWhenNoRule ? QString() : result.message;
        return result;
    }
    for (const arp::CFGWFRULE *rule : rules) {
        const RuleOutcome outcome = m_evaluator->evaluate(rule->WFEXP, view);
        if (outcome.verdict == RuleOutcome::Verdict::Satisfied) {
            continue;
        }
        result.allowed = false;
        result.wfResult = WfResultRejected;
        result.RULEID = rule->RULEID;
        switch (outcome.verdict) {
            case RuleOutcome::Verdict::Violated: {
                result.WARNINGCODE = outcome.warningCode;
                const arp::CFGWFRULEWARNINGTYPE *warning =
                    outcome.warningCode > 0 ? m_config->findWarning(outcome.warningCode) : nullptr;
                if (warning != nullptr && !warning->WARNINGINFO.trimmed().isEmpty()) {
                    result.WARNINGTYPEID = warning->WARNINGTYPEID;
                    result.message = warning->WARNINGINFO.trimmed();
                } else {
                    result.message = tr("不满足五防规则（规则 %1）").arg(rule->RULEID);
                }
                break;
            }
            case RuleOutcome::Verdict::StateUnknown:
                result.message =
                    tr("相关设备状态不明，五防规则无法判断（规则 %1）").arg(rule->RULEID);
                break;
            case RuleOutcome::Verdict::Invalid:
            case RuleOutcome::Verdict::Satisfied:
                result.source = CheckSource::Config;
                result.message = tr("五防规则有误，无法判断（规则 %1）").arg(rule->RULEID);
                result.detail = outcome.detail;
                break;
        }
        result.cause = result.message;
        return result;
    }
    result.allowed = true;
    result.wfResult = WfResultPassed;
    result.message = tr("五防校验通过");
    return result;
}

}  // namespace wf
}  // namespace arp
