#include "arp/wf/topology_checker.h"

#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include <cmath>

namespace arp {
namespace wf {

namespace {

const double kDefaultLoadCurrentThreshold = 0.5;

QString nodeLabel(const TopologyGraph &graph, qint64 nodeId) {
    const TopoNode *node = graph.findNode(nodeId);
    if (node != nullptr && !node->name.trimmed().isEmpty()) {
        return node->name.trimmed();
    }
    return QString::number(nodeId);
}

QString edgeLabel(const TopoEdge &edge) {
    if (!edge.name.trimmed().isEmpty()) {
        return edge.name.trimmed();
    }
    return QString::number(edge.equipId > 0 ? edge.equipId : edge.edgeId);
}

}  // namespace

TopologyChecker::TopologyChecker(const WfConfig *config, const TopologyGraph *graph)
    : m_config(config), m_graph(graph), m_loadCurrentThreshold(kDefaultLoadCurrentThreshold) {}

void TopologyChecker::setGroundSignModelIds(const QSet<qint64> &modelIds) {
    m_groundSignModels = modelIds;
}

void TopologyChecker::setLoadCurrentThreshold(double amps) {
    m_loadCurrentThreshold = amps > 0.0 ? amps : kDefaultLoadCurrentThreshold;
}

QSet<qint64> TopologyChecker::groundedEquipsOf(const OperationRequest &request) const {
    QSet<qint64> out;
    if (m_groundSignModels.isEmpty() || m_config == nullptr) {
        return out;
    }
    const QList<arp::HISSIGNDATA> &signs =
        (request.rehearsal && request.hasSimulatedSigns) ? request.simulatedActiveSigns
                                                         : m_config->tables().activeSigns;
    for (int i = 0; i < signs.size(); ++i) {
        const arp::HISSIGNDATA &s = signs.at(i);
        if (s.SIGNONLINE != 0 && !s.OVERTIME.isValid() && s.EQUIPID > 0 &&
            m_groundSignModels.contains(s.MODELID)) {
            out.insert(s.EQUIPID);
        }
    }
    return out;
}

void TopologyChecker::check(const OperationRequest &request, const StateView &view, Callback done) {
    done(checkNow(request, view));
}

CheckResult TopologyChecker::checkNow(const OperationRequest &original,
                                      const StateView &view) const {
    OperationRequest request = original;
    if (m_config != nullptr) {
        completeRequest(*m_config, &request);
    }

    CheckResult result;
    result.source = CheckSource::Topology;
    if (m_graph == nullptr) {
        result.allowed = true;
        result.wfResult = WfResultPassed;
        result.message = tr("未配置一次拓扑图，拓扑校验跳过");
        return result;
    }

    const TopoEdge *target = nullptr;
    if (request.EQUIPID > 0) {
        target = m_graph->findEdgeByEquip(request.EQUIPID);
    }
    if (target == nullptr && request.YXID > 0) {
        target = m_graph->findEdgeByDigital(request.YXID);
    }
    if (target == nullptr) {
        result.allowed = true;
        result.wfResult = WfResultPassed;
        result.message = tr("该设备未纳入一次拓扑图，交由规则五防判别");
        return result;
    }

    const QSet<qint64> groundedEquips = groundedEquipsOf(request);
    const TopoState state = m_graph->evaluate(view, groundedEquips);

    // 1. 故障安全：目标支路或相邻连通区域存在状态不明开关时拒绝操作。
    if (state.edgeUnknown.value(target->edgeId, false)) {
        result.allowed = false;
        result.wfResult = WfResultRejected;
        result.message = tr("拓扑防误不通过：%1 当前位置状态不明（遥信 %2）")
                             .arg(edgeLabel(*target))
                             .arg(target->stateYxId);
        result.cause = result.message;
        return result;
    }
    qint64 unknownYx = 0;
    if (m_graph->hasUnknownEdgeNear(target->nodeA, state, &unknownYx) ||
        m_graph->hasUnknownEdgeNear(target->nodeB, state, &unknownYx)) {
        result.allowed = false;
        result.wfResult = WfResultRejected;
        result.message =
            tr("拓扑防误不通过：相关一次设备状态不明（遥信 %1），拒绝冒险操作").arg(unknownYx);
        result.cause = result.message;
        return result;
    }

    const bool closing = (request.OPERTYPE == kOperTypeClose);
    const bool opening = (request.OPERTYPE == kOperTypeOpen);

    // 2. 接地刀闸：严禁带电合接地刀闸（第 3 防）。
    if (target->kind == TopoEdgeKind::GroundSwitch) {
        if (closing) {
            const bool liveA = m_graph->reachesLiveSource(target->nodeA, target->edgeId, state, view);
            const bool liveB = m_graph->reachesLiveSource(target->nodeB, target->edgeId, state, view);
            if (liveA || liveB) {
                const qint64 liveNode = liveA ? target->nodeA : target->nodeB;
                result.allowed = false;
                result.wfResult = WfResultRejected;
                result.message = tr("拓扑防误不通过：防带电合接地刀闸（%1 当前带电）")
                                     .arg(nodeLabel(*m_graph, liveNode));
                result.cause = result.message;
                return result;
            }
        }
        result.allowed = true;
        result.wfResult = WfResultPassed;
        result.message = tr("拓扑防误校验通过");
        return result;
    }

    // 3. 断路器、负荷开关、隔离开关与熔断器合闸：严禁带接地线/接地刀闸合闸（第 4 防）。
    if (closing &&
        (target->kind == TopoEdgeKind::Breaker || target->kind == TopoEdgeKind::LoadSwitch ||
         target->kind == TopoEdgeKind::Disconnector || target->kind == TopoEdgeKind::Fuse)) {
        // 先拦截直接挂在待合开关设备本身的临时接地线牌，避免 sideIsGrounded 因忽略 ignoreEdgeId 而漏判。
        if (target->equipId > 0 && groundedEquips.contains(target->equipId)) {
            result.allowed = false;
            result.wfResult = WfResultRejected;
            result.message = tr("拓扑防误不通过：防带接地线（接地刀闸）合闸（%1 挂有临时接地线）")
                                 .arg(edgeLabel(*target));
            result.cause = result.message;
            return result;
        }
        const bool groundA =
            m_graph->sideIsGrounded(target->nodeA, target->edgeId, state, groundedEquips);
        const bool groundB =
            m_graph->sideIsGrounded(target->nodeB, target->edgeId, state, groundedEquips);
        if (groundA || groundB) {
            const qint64 gNode = groundA ? target->nodeA : target->nodeB;
            result.allowed = false;
            result.wfResult = WfResultRejected;
            result.message = tr("拓扑防误不通过：防带接地线（接地刀闸）合闸（%1 侧处于接地状态）")
                                 .arg(nodeLabel(*m_graph, gNode));
            result.cause = result.message;
            return result;
        }
    }

    // 4. 负荷开关合闸：允许开断正常负荷电流，但无等电位旁通时严禁非同期合环并列两个独立电源。
    if (target->kind == TopoEdgeKind::LoadSwitch && closing) {
        const bool equipotential =
            m_graph->hasAlternateClosedPath(target->nodeA, target->nodeB, target->edgeId, state);
        if (!equipotential) {
            const bool srcA = m_graph->reachesLiveSource(target->nodeA, target->edgeId, state, view);
            const bool srcB = m_graph->reachesLiveSource(target->nodeB, target->edgeId, state, view);
            if (srcA && srcB) {
                result.allowed = false;
                result.wfResult = WfResultRejected;
                result.message = tr("拓扑防误不通过：禁止用负荷开关 %1 合环或并列两个独立电源")
                                     .arg(edgeLabel(*target));
                result.cause = result.message;
                return result;
            }
        }
    }

    // 5. 隔离开关（刀闸）与跌落式熔断器：严禁带负荷拉、合（第 2 防），精准放行双母线/旁路等电位旁通。
    if ((target->kind == TopoEdgeKind::Disconnector || target->kind == TopoEdgeKind::Fuse) &&
        (opening || closing)) {
        const bool isFuse = (target->kind == TopoEdgeKind::Fuse);
        const bool equipotential =
            m_graph->hasAlternateClosedPath(target->nodeA, target->nodeB, target->edgeId, state);
        if (!equipotential) {
            if (opening && target->currentYcId > 0) {
                PointState yc;
                if (view.readAnalog(target->currentYcId, &yc) && yc.usable &&
                    std::fabs(yc.value) > m_loadCurrentThreshold) {
                    result.allowed = false;
                    result.wfResult = WfResultRejected;
                    result.message =
                        isFuse
                            ? tr("拓扑防误不通过：防带负荷拉熔断器（%1 监测到负荷电流 %2 A）")
                                  .arg(edgeLabel(*target))
                                  .arg(QString::number(yc.value, 'f', 2))
                            : tr("拓扑防误不通过：防带负荷拉隔离开关（%1 监测到负荷电流 %2 A）")
                                  .arg(edgeLabel(*target))
                                  .arg(QString::number(yc.value, 'f', 2));
                    result.cause = result.message;
                    return result;
                }
            }
            const bool srcA = m_graph->reachesLiveSource(target->nodeA, target->edgeId, state, view);
            const bool srcB = m_graph->reachesLiveSource(target->nodeB, target->edgeId, state, view);
            const bool loadA = m_graph->reachesLoadOrClosedBreaker(target->nodeA, target->edgeId, state);
            const bool loadB = m_graph->reachesLoadOrClosedBreaker(target->nodeB, target->edgeId, state);

            if (closing && srcA && srcB) {
                result.allowed = false;
                result.wfResult = WfResultRejected;
                result.message =
                    isFuse ? tr("拓扑防误不通过：禁止用熔断器 %1 合环或并列两个独立电源")
                                 .arg(edgeLabel(*target))
                           : tr("拓扑防误不通过：禁止用隔离开关 %1 合环或并列两个独立电源")
                                 .arg(edgeLabel(*target));
                result.cause = result.message;
                return result;
            }
            if ((srcA && loadB) || (srcB && loadA)) {
                result.allowed = false;
                result.wfResult = WfResultRejected;
                if (isFuse) {
                    result.message =
                        opening
                            ? tr("拓扑防误不通过：防带负荷拉熔断器（%1 负荷侧未断开）")
                                  .arg(edgeLabel(*target))
                            : tr("拓扑防误不通过：防带负荷合熔断器（%1 负荷侧未断开）")
                                  .arg(edgeLabel(*target));
                } else {
                    result.message =
                        opening
                            ? tr("拓扑防误不通过：防带负荷拉隔离开关（%1 串联断路器或负荷未断开）")
                                  .arg(edgeLabel(*target))
                            : tr("拓扑防误不通过：防带负荷合隔离开关（%1 负荷侧断路器未断开）")
                                  .arg(edgeLabel(*target));
                }
                result.cause = result.message;
                return result;
            }
        }
    }

    result.allowed = true;
    result.wfResult = WfResultPassed;
    result.message = tr("拓扑防误校验通过");
    return result;
}

CompositeChecker::CompositeChecker(Checker *primary, Checker *secondary)
    : m_primary(primary), m_secondary(secondary) {}

void CompositeChecker::check(const OperationRequest &request, const StateView &view,
                             Callback done) {
    if (m_primary == nullptr && m_secondary == nullptr) {
        CheckResult res;
        res.allowed = true;
        res.wfResult = WfResultPassed;
        res.source = CheckSource::NotChecked;
        res.message = tr("未配置校验器");
        done(res);
        return;
    }
    if (m_primary == nullptr) {
        m_secondary->check(request, view, done);
        return;
    }
    if (m_secondary == nullptr) {
        m_primary->check(request, view, done);
        return;
    }
    Checker *secondary = m_secondary;
    m_primary->check(request, view,
                     [request, &view, secondary, done](const CheckResult &first) {
                         if (!first.allowed || first.wfResult != WfResultPassed) {
                             done(first);
                             return;
                         }
                         secondary->check(request, view, done);
                     });
}

}  // namespace wf
}  // namespace arp
