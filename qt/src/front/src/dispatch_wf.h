#ifndef ARP_FRONT_DISPATCH_WF_H
#define ARP_FRONT_DISPATCH_WF_H

#include "arp/wf/checker.h"
#include "arp/wf/rtdb_state_view.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QString>

#include <memory>

namespace arp {
namespace wf {
class Gate;
class IntegratedChecker;
class LuaRuleEvaluator;
class WfConfig;
struct WfTables;
}  // namespace wf

namespace front {

// 调度遥控的五防（用户 2026-11-14 定：调度经 IEC 104 转发下来的遥控要经五防）。
// 按库里的五防配置装好 arp_wf 的入口（Gate），实时断面读本进程附着的实时库：
//  - 一体化：按 CFGWFRULE 校验；
//  - 独立五防装置：前置要自己连五防机，厂家规约驱动还没有，按「没有接入五防装置」处理，即五防不可用：
//    WFINVALIDYK 非 0 的遥控按设置允许，其余拒绝；
//  - 五防配置读不出：一律按五防不可用拒绝（不看 WFINVALIDYK，遥控的配置也没读到）。
class DispatchWf {
    Q_DECLARE_TR_FUNCTIONS(arp::front::DispatchWf)

public:
    explicit DispatchWf(const rtdb::RtdbMng* realtime);
    ~DispatchWf();

    DispatchWf(const DispatchWf&) = delete;
    DispatchWf& operator=(const DispatchWf&) = delete;

    void load(const wf::WfTables& tables);
    void fail(const QString& reason);

    wf::Checker* checker() const;
    const wf::StateView* view() const;
    // 写进前置日志的一句话：五防方式。
    QString summary() const;

private:
    // 五防配置读不出时的校验器：一律五防不可用。
    class Unavailable : public wf::Checker {
    public:
        explicit Unavailable(const QString& reason);
        void check(const wf::OperationRequest& request, const wf::StateView& view,
                   Callback done) override;

    private:
        QString m_reason;
    };

    wf::RtdbStateView m_view;
    std::unique_ptr<wf::WfConfig> m_config;
    std::unique_ptr<wf::LuaRuleEvaluator> m_evaluator;
    std::unique_ptr<wf::IntegratedChecker> m_integrated;
    std::unique_ptr<wf::Gate> m_gate;
    std::unique_ptr<Unavailable> m_unavailable;
    QString m_summary;
};

}  // namespace front
}  // namespace arp

#endif
