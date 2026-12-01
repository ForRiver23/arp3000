#include "wf_rule_hint.h"

#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_config_loader.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"

namespace arp {
namespace scada {

WfRuleHint::WfRuleHint()
{
}

WfRuleHint::~WfRuleHint()
{
}

bool WfRuleHint::load(arp::db::Database *db, QString *error)
{
    m_config.reset();
    m_evaluator.reset();
    wf::WfTables tables;
    const wf::WfConfigLoader loader;
    if (!loader.load(*db, &tables, error)) {
        return false;
    }
    m_config.reset(new wf::WfConfig(tables));
    m_evaluator.reset(new wf::LuaRuleEvaluator());
    return true;
}

void WfRuleHint::swap(WfRuleHint *other)
{
    if (other == nullptr) {
        return;
    }
    m_config.swap(other->m_config);
    m_evaluator.swap(other->m_evaluator);
}

QString WfRuleHint::hintFor(qint64 ruleId, const rtdb::RtdbMng *realtime)
{
    if (!m_config || !m_evaluator || ruleId == 0) {
        return QString();
    }
    const QList<arp::CFGWFRULE> &rules = m_config->tables().rules;
    for (int i = 0; i < rules.size(); ++i) {
        const arp::CFGWFRULE &rule = rules.at(i);
        if (rule.RULEID != ruleId || !wf::ruleValid(rule.VALID)) {
            continue;
        }
        const wf::RtdbStateView view(realtime);
        const wf::RuleOutcome outcome = m_evaluator->evaluate(rule.WFEXP, view);
        if (outcome.verdict != wf::RuleOutcome::Verdict::Violated || outcome.warningCode <= 0) {
            return QString();
        }
        const arp::CFGWFRULEWARNINGTYPE *warning = m_config->findWarning(outcome.warningCode);
        return warning == nullptr ? QString() : warning->WARNINGINFO.trimmed();
    }
    return QString();
}

}  // namespace scada
}  // namespace arp
