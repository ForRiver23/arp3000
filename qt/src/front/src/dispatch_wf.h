#ifndef ARP_FRONT_DISPATCH_WF_H
#define ARP_FRONT_DISPATCH_WF_H

#include "arp/wf/checker.h"
#include "arp/wf/rtdb_state_view.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QString>

#include <memory>

namespace arp {
namespace db {
class Database;
}
namespace wf {
class Gate;
class IntegratedChecker;
class LuaRuleEvaluator;
class WfConfig;
struct WfTables;
}  // namespace wf

namespace front {

// 调度遥控的五防与挂牌硬闭锁（用户 2026-11-14 定调度遥控经五防；2026-11-29 确认挂牌后对远方调度 IEC 104
// 遥控同样强制硬闭锁）。按库里的配置装好 arp_wf 的入口（Gate），实时断面读本进程附着的实时库：
//  - 挂牌硬闭锁：每次调度遥控校验前若配置了数据库路径则同步刷新 CFGSIGNMODEL 与在线 HISSIGNDATA，
//    无论 ISWFEXIST / WFLOCK / NEEDWFCHECK / WFINVALIDYK 取何值均强制硬闭锁；库瞬断时保留已有挂牌缓存；
//  - 一体化：按 CFGWFRULE 及间隔闭锁遥信校验；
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

    // 给出数据库配置文件路径后，每次调度遥控受理前实时复核在线挂牌，消除配置版本轮询窗口。
    void setDatabaseIni(const QString& dbIniPath);
    void load(const wf::WfTables& tables);
    void fail(const QString& reason);
    void markUnavailable(const QString& reason);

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

    // 校验入口包装：调用 Gate::check 前同步刷新在线挂牌。
    class LiveGate : public wf::Checker {
    public:
        explicit LiveGate(DispatchWf* owner);
        void check(const wf::OperationRequest& request, const wf::StateView& view,
                   Callback done) override;

    private:
        DispatchWf* m_owner;
    };

    void refreshActiveSigns();

    wf::RtdbStateView m_view;
    QString m_dbIniPath;
    std::unique_ptr<db::Database> m_signDb;
    bool m_signDbFailed;
    std::unique_ptr<wf::WfConfig> m_config;
    std::unique_ptr<wf::LuaRuleEvaluator> m_evaluator;
    std::unique_ptr<wf::IntegratedChecker> m_integrated;
    std::unique_ptr<wf::Gate> m_gate;
    std::unique_ptr<LiveGate> m_liveGate;
    std::unique_ptr<Unavailable> m_unavailable;
    QString m_summary;
};

}  // namespace front
}  // namespace arp

#endif
