#ifndef ARP_WF_INTEGRATED_CHECKER_H
#define ARP_WF_INTEGRATED_CHECKER_H

#include "arp/wf/export.h"

#include "arp/wf/checker.h"

#include <QCoreApplication>

namespace arp {
namespace wf {

class RuleEvaluator;

// 一体化五防：取该操作的有效规则（CFGWFRULE，取法见 wf_convention.h），逐条求值，
// 任一条不满足即不通过，返回该条的 RULEID 与提示（CFGWFRULEWARNINGTYPE.WARNINGINFO）。
// check 在本调用里同步回调。
class ARP_WF_EXPORT IntegratedChecker : public Checker {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::IntegratedChecker)

public:
    // config、evaluator 不归本类所有。
    IntegratedChecker(const WfConfig *config, RuleEvaluator *evaluator);

    void check(const OperationRequest &request, const StateView &view, Callback done) override;
    CheckResult checkNow(const OperationRequest &request, const StateView &view);
    const WfConfig *config() const { return m_config; }

private:
    const WfConfig *m_config;
    RuleEvaluator *m_evaluator;
};

}  // namespace wf
}  // namespace arp

#endif
