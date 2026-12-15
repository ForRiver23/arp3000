#include "dispatch_wf.h"

#include "arp/db/database.h"
#include "arp/front/front_log.h"
#include "arp/wf/gate.h"
#include "arp/wf/integrated_checker.h"
#include "arp/wf/rule_evaluator.h"
#include "arp/wf/sign_store.h"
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

DispatchWf::LiveGate::LiveGate(DispatchWf* owner) : m_owner(owner) {}

void DispatchWf::LiveGate::check(const wf::OperationRequest& request, const wf::StateView& view,
                                 Callback done)
{
    m_owner->refreshActiveSigns();
    m_owner->m_gate->check(request, view, done);
}

DispatchWf::DispatchWf(const rtdb::RtdbMng* realtime)
    : m_view(realtime),
      m_dbIniPath(),
      m_signDb(),
      m_signDbFailed(false),
      m_unavailable(new Unavailable(tr("五防配置尚未加载"))),
      m_summary(tr("五防配置尚未加载，调度遥控按故障安全拒绝"))
{
}

DispatchWf::~DispatchWf()
{
    if (m_signDb && m_signDb->isOpen()) {
        m_signDb->close();
    }
    m_signDb.reset();
}

void DispatchWf::setDatabaseIni(const QString& dbIniPath)
{
    if (m_dbIniPath != dbIniPath) {
        m_dbIniPath = dbIniPath;
        if (m_signDb && m_signDb->isOpen()) {
            m_signDb->close();
        }
        m_signDb.reset();
        m_signDbFailed = false;
    }
}

void DispatchWf::refreshActiveSigns()
{
    if (!m_config || m_dbIniPath.isEmpty()) {
        return;
    }
    QString error;
    if (!m_signDb) {
        m_signDb.reset(new db::Database());
        if (!m_signDb->loadFromIni(m_dbIniPath, &error) || !m_signDb->open(&error)) {
            m_signDb.reset();
            if (!m_signDbFailed) {
                m_signDbFailed = true;
                logError(QStringLiteral("调度遥控刷新在线挂牌连库失败，沿用已缓存挂牌：%1").arg(error));
            }
            return;
        }
    } else if (!m_signDb->isOpen() && !m_signDb->open(&error)) {
        m_signDb.reset();
        if (!m_signDbFailed) {
            m_signDbFailed = true;
            logError(QStringLiteral("调度遥控刷新在线挂牌重连失败，沿用已缓存挂牌：%1").arg(error));
        }
        return;
    }
    QList<arp::CFGSIGNMODEL> models;
    QList<arp::HISSIGNDATA> signs;
    if (!wf::SignStore::loadModels(*m_signDb, &models, &error)
        || !wf::SignStore::loadActiveSigns(*m_signDb, &signs, &error)) {
        m_signDb->close();
        if (!m_signDbFailed) {
            m_signDbFailed = true;
            logError(QStringLiteral("调度遥控刷新在线挂牌查询失败，沿用已缓存挂牌：%1").arg(error));
        }
        return;
    }
    m_signDbFailed = false;
    m_config->setSignModels(models);
    m_config->setActiveSigns(signs);
}

void DispatchWf::load(const wf::WfTables& tables)
{
    m_unavailable.reset();
    m_liveGate.reset();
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
    m_liveGate.reset(new LiveGate(this));
    switch (mode) {
        case wf::WfMode::None:
            m_summary = tr("本站不经五防，调度遥控仍执行挂牌硬闭锁校验");
            break;
        case wf::WfMode::Integrated:
            m_summary = tr("调度遥控经一体化五防与挂牌硬闭锁校验，规则 %1 条").arg(tables.rules.size());
            break;
        case wf::WfMode::Device:
            m_summary = tr("五防为独立装置方式，前置没有接入五防装置：调度遥控按五防不可用处理，挂牌硬闭锁照常生效");
            break;
        case wf::WfMode::Unknown:
            m_summary = tr("五防方式设置有误：调度遥控按五防不可用处理，挂牌硬闭锁照常生效");
            break;
    }
}

void DispatchWf::fail(const QString& reason)
{
    markUnavailable(reason);
}

void DispatchWf::markUnavailable(const QString& reason)
{
    m_liveGate.reset();
    m_gate.reset();
    m_integrated.reset();
    m_evaluator.reset();
    m_config.reset();
    if (m_signDb && m_signDb->isOpen()) {
        m_signDb->close();
    }
    m_signDb.reset();
    m_unavailable.reset(new Unavailable(reason));
    m_summary = tr("五防配置读不出，调度遥控一律拒绝：%1").arg(reason);
}

wf::Checker* DispatchWf::checker() const
{
    if (m_liveGate) {
        return m_liveGate.get();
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
