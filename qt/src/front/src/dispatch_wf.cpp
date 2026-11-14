#include "dispatch_wf.h"

#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

namespace arp {
namespace front {

DispatchWf::Unavailable::Unavailable(const QString& reason) : m_reason(reason) {}

void DispatchWf::Unavailable::check(const wf::OperationRequest& request,
                                    const wf::StateView& view, Callback done)
{
    Q_UNUSED(request);
    Q_UNUSED(view);
    wf::CheckResult result;
    result.allowed = false;
    result.wfResult = wf::WfResultUnavailable;
    result.source = wf::CheckSource::Config;
    result.message = tr("五防配置读不出，五防不可用，按不通过处理");
    result.detail = m_reason;
    done(result);
}

DispatchWf::DispatchWf(const rtdb::RtdbMng* realtime) : m_view(realtime) {}

DispatchWf::~DispatchWf() {}

void DispatchWf::load(const wf::WfTables& tables)
{
    m_unavailable.reset();
    m_gate.reset();
    m_integrated.reset();
    m_config.reset(new wf::WfConfig(tables));
    m_evaluator.reset(new wf::LuaRuleEvaluator());
    const arp::SYSINFOTABLE& sys = m_config->sysInfo();
    const wf::WfMode mode = wf::wfModeOf(sys.ISWFEXIST, sys.WFTYPE);
    wf::Checker* inner = nullptr;
    if (mode == wf::WfMode::Integrated) {
        m_integrated.reset(new wf::IntegratedChecker(m_config.get(), m_evaluator.get()));
        inner = m_integrated.get();
    }
    m_gate.reset(new wf::Gate(m_config.get(), inner));
    switch (mode) {
        case wf::WfMode::None:
            m_summary = tr("本站不经五防，调度遥控不做五防校验");
            break;
        case wf::WfMode::Integrated:
            m_summary = tr("调度遥控经一体化五防校验，规则 %1 条").arg(tables.rules.size());
            break;
        case wf::WfMode::Device:
            m_summary = tr("五防为独立装置方式，前置没有接入五防装置：调度遥控按五防不可用处理");
            break;
        case wf::WfMode::Unknown:
            m_summary = tr("五防方式设置有误：调度遥控按五防不可用处理");
            break;
    }
}

void DispatchWf::fail(const QString& reason)
{
    m_gate.reset();
    m_integrated.reset();
    m_config.reset();
    m_unavailable.reset(new Unavailable(reason));
    m_summary = tr("五防配置读不出，调度遥控一律拒绝：%1").arg(reason);
}

wf::Checker* DispatchWf::checker() const
{
    if (m_gate) {
        return m_gate.get();
    }
    return m_unavailable.get();
}

const wf::StateView* DispatchWf::view() const
{
    return &m_view;
}

QString DispatchWf::summary() const
{
    return m_summary;
}

}  // namespace front
}  // namespace arp
