#include "wf_rule_hint.h"

#include "arp/wf/integrated_checker.h"
#include "arp/wf/operation.h"
#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_config_loader.h"
#include "arp/wf/wf_convention.h"

#include "arp/db/database.h"

#include <QCoreApplication>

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
    m_integrated.reset();
    m_config.reset();
    m_evaluator.reset();
    wf::WfTables tables;
    const wf::WfConfigLoader loader;
    if (!loader.load(*db, &tables, error)) {
        return false;
    }
    m_config.reset(new wf::WfConfig(tables));
    m_evaluator.reset(new wf::LuaRuleEvaluator());
    m_integrated.reset(new wf::IntegratedChecker(m_config.get(), m_evaluator.get()));
    return true;
}

void WfRuleHint::swap(WfRuleHint *other)
{
    if (other == nullptr) {
        return;
    }
    m_config.swap(other->m_config);
    m_evaluator.swap(other->m_evaluator);
    m_integrated.swap(other->m_integrated);
}

void WfRuleHint::syncSigns(const QVector<CfgSignModel> &models, const QVector<ActiveSign> &signs)
{
    if (!m_config) {
        return;
    }
    QList<arp::CFGSIGNMODEL> wfModels;
    wfModels.reserve(models.size());
    for (int i = 0; i < models.size(); ++i) {
        const CfgSignModel &src = models.at(i);
        arp::CFGSIGNMODEL row;
        row.SIGNID = src.SIGNID;
        row.SIGNNAME = src.SIGNNAME;
        row.BANOBJECT = src.BANOBJECT;
        row.BANTYPE = src.BANTYPE;
        wfModels.append(row);
    }
    QList<arp::HISSIGNDATA> wfSigns;
    wfSigns.reserve(signs.size());
    for (int i = 0; i < signs.size(); ++i) {
        const ActiveSign &src = signs.at(i);
        arp::HISSIGNDATA row;
        row.ID = src.ID;
        row.MODELID = src.MODELID;
        row.EQUIPID = src.EQUIPID;
        row.CREATEPERSON = src.CREATEPERSON;
        row.SIGNONLINE = src.SIGNONLINE;
        wfSigns.append(row);
    }
    m_config->setSignModels(wfModels);
    m_config->setActiveSigns(wfSigns);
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

WfVerifyResult WfRuleHint::verify(const SysInfo &sysInfo, const RtControl &row,
                                  const ControlCommand &command, const rtdb::RtdbMng *realtime)
{
    WfVerifyResult out;
    // 仅在启用本地一体化五防（ISWFEXIST!=0 && WFTYPE==1）时由服务端独立复算；
    // WFTYPE==2（独立五防装置）或 WFTYPE==0（未指定方式）沿用前置/人机结论，避免误伤独立五防与兼容夹具。
    if (wf::wfModeOf(sysInfo.ISWFEXIST, sysInfo.WFTYPE) != wf::WfMode::Integrated) {
        return out;
    }
    out.active = true;
    if (!m_config || !m_integrated || realtime == nullptr) {
        out.wfResult = wf_result::Unavailable;
        out.wfHint = QCoreApplication::translate("WfRuleHint", "服务端一体化五防配置未就绪");
        return out;
    }

    wf::OperationRequest req;
    req.CTRLSIGNALID = row.CTRLSIGNALID;
    req.EQUIPID = row.EQUIPID;
    req.BAYID = row.BAYID;
    req.SITEID = row.SITEID;
    req.OPERTYPE = command.OPERTYPE;
    req.operatorName = command.OPERATORNAME;
    req.supervisorName = command.SUPERVISORNAME;
    req.ticketId = command.ticketId;
    req.ticketItem = command.ticketItem;

    // 1. 挂牌硬闭锁二次兜底核验。
    const wf::SignBlockInfo signBlock = m_config->checkSignBlock(
        req.EQUIPID, req.CTRLSIGNALID, req.OPERTYPE, req.BAYID, req.SITEID);
    if (signBlock.blocked) {
        out.wfResult = wf_result::Rejected;
        out.wfRuleId = 0;
        out.wfHint = signBlock.reason;
        return out;
    }

    // 2. 基于实时库最新断面独立复算全部 CFGWFRULE（支持规则与提示编码）。
    const wf::RtdbStateView view(realtime);
    const wf::CheckResult checked = m_integrated->checkNow(req, view);
    out.wfResult = checked.wfResult;
    out.wfRuleId = checked.RULEID;
    if (checked.wfResult == wf_result::Rejected) {
        if (checked.WARNINGCODE > 0) {
            const arp::CFGWFRULEWARNINGTYPE *warning = m_config->findWarning(checked.WARNINGCODE);
            if (warning != nullptr && !warning->WARNINGINFO.trimmed().isEmpty()) {
                out.wfHint = warning->WARNINGINFO.trimmed();
            }
        }
        if (out.wfHint.isEmpty()) {
            out.wfHint = checked.cause.isEmpty() ? checked.message : checked.cause;
        }
    }
    return out;
}

}  // namespace scada
}  // namespace arp
