#ifndef ARP_WF_TOPOLOGY_CHECKER_H
#define ARP_WF_TOPOLOGY_CHECKER_H

#include "arp/wf/export.h"

#include "arp/wf/checker.h"
#include "arp/wf/topology_graph.h"

#include <QCoreApplication>
#include <QSet>
#include <QtGlobal>

#include <memory>

namespace arp {
namespace wf {

class WfConfig;

// 基于一次电气拓扑图的防误校验器（与 CFGWFRULE 公式防误互补，覆盖：
//   - 遥信缺失/品质不可用 fail-safe 拒绝；
//   - 防带接地线/接地刀闸合闸（支持挂牌表中的临时接地线模板 ID 纳入拓扑接地岛）；
//   - 防带电合接地刀闸；
//   - 防带负荷拉合隔离开关，并精确识别双母线/旁路等电位闭环旁通；
//   - 防用隔离开关合环或并列独立电源）。
class ARP_WF_EXPORT TopologyChecker : public Checker {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::TopologyChecker)

public:
    // config、graph 不归本类所有。
    TopologyChecker(const WfConfig *config, const TopologyGraph *graph);

    // 指定哪些 CFGSIGNMODEL.SIGNID 表示「临时接地线 / 已接地」牌：对应设备在挂该类牌时自动计入接地岛。
    void setGroundSignModelIds(const QSet<qint64> &modelIds);
    // 支路电流遥测判定带负荷的阈值（安培，缺省 0.5 A）。
    void setLoadCurrentThreshold(double amps);

    void check(const OperationRequest &request, const StateView &view, Callback done) override;
    CheckResult checkNow(const OperationRequest &request, const StateView &view) const;
    const WfConfig *config() const { return m_config; }
    const TopologyGraph *graph() const { return m_graph; }

private:
    QSet<qint64> groundedEquipsOf(const OperationRequest &request) const;

    const WfConfig *m_config;
    const TopologyGraph *m_graph;
    QSet<qint64> m_groundSignModels;
    double m_loadCurrentThreshold;
};

// 组合防误校验器：串联执行多个 Checker（典型组合：先拓扑防误 TopologyChecker，再规则公式 IntegratedChecker）；
// 任一校验器拒绝或不可用立即短路返回，全部通过才返回通过。
class ARP_WF_EXPORT CompositeChecker : public Checker {
    Q_DECLARE_TR_FUNCTIONS(arp::wf::CompositeChecker)

public:
    // primary、secondary 不归本类所有，均可为空。
    CompositeChecker(Checker *primary, Checker *secondary);
    ~CompositeChecker() override;

    void check(const OperationRequest &request, const StateView &view, Callback done) override;

private:
    Checker *m_primary;
    Checker *m_secondary;
    std::shared_ptr<Checker *> m_secondaryGuard;
};

}  // namespace wf
}  // namespace arp

#endif
