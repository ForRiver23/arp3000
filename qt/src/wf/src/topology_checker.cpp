#include "arp/wf/topology_checker.h"

#include "arp/wf/integrated_checker.h"
#include "arp/wf/rtdb_state_view.h"
#include "arp/wf/state_view.h"
#include "arp/wf/wf_config.h"
#include "arp/wf/wf_convention.h"

#include "arp/rtdb/rtdb_mng.h"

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

            if ((closing || opening) && srcA && srcB) {
                result.allowed = false;
                result.wfResult = WfResultRejected;
                if (closing) {
                    result.message =
                        isFuse ? tr("拓扑防误不通过：禁止用熔断器 %1 合环或并列两个独立电源")
                                     .arg(edgeLabel(*target))
                               : tr("拓扑防误不通过：禁止用隔离开关 %1 合环或并列两个独立电源")
                                     .arg(edgeLabel(*target));
                } else {
                    result.message =
                        isFuse ? tr("拓扑防误不通过：禁止用熔断器 %1 解环或解列两个独立电源")
                                     .arg(edgeLabel(*target))
                               : tr("拓扑防误不通过：禁止用隔离开关 %1 解环或解列两个独立电源")
                                     .arg(edgeLabel(*target));
                }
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

namespace {

void harvestFormulaNumbers(const QString &expr, QSet<qint64> *ids) {
    qint64 cur = 0;
    bool inNum = false;
    for (int i = 0; i < expr.size(); ++i) {
        const QChar ch = expr.at(i);
        if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9')) {
            inNum = true;
            if (cur <= 1000000000000LL) {
                cur = cur * 10 + static_cast<qint64>(ch.unicode() - static_cast<ushort>('0'));
            }
        } else {
            if (inNum && cur > 0) {
                ids->insert(cur);
            }
            cur = 0;
            inNum = false;
        }
    }
    if (inNum && cur > 0) {
        ids->insert(cur);
    }
}

std::shared_ptr<StateView> captureAsyncView(const StateView &view, const OperationRequest &request,
                                            Checker *secondary) {
    if (const SimulatedStateView *sim = dynamic_cast<const SimulatedStateView *>(&view)) {
        return sim->detachedSnapshot();
    }
    if (const RtdbStateView *rtdbView = dynamic_cast<const RtdbStateView *>(&view)) {
        if (rtdbView->realtime() == &rtdb::RtdbMng::instance()) {
            return std::shared_ptr<StateView>(new RtdbStateView(&rtdb::RtdbMng::instance()));
        }
    }
    // 兜底：对自定义 StateView 子类，按 secondary 关联配置与拓扑预取测点构建独立快照，杜绝捕获 &view 悬空引用。
    std::shared_ptr<SimulatedStateView> snap(new SimulatedStateView(nullptr, true));
    QSet<qint64> yxIds;
    QSet<qint64> ycIds;
    if (request.YXID > 0) {
        yxIds.insert(request.YXID);
    }
    const WfConfig *cfg = nullptr;
    const TopologyGraph *graph = nullptr;
    if (const TopologyChecker *tc = dynamic_cast<const TopologyChecker *>(secondary)) {
        cfg = tc->config();
        graph = tc->graph();
    } else if (const IntegratedChecker *ic = dynamic_cast<const IntegratedChecker *>(secondary)) {
        cfg = ic->config();
    }
    if (graph != nullptr) {
        for (int i = 0; i < graph->nodes().size(); ++i) {
            if (graph->nodes().at(i).liveYxId > 0) {
                yxIds.insert(graph->nodes().at(i).liveYxId);
            }
        }
        for (int i = 0; i < graph->edges().size(); ++i) {
            const TopoEdge &e = graph->edges().at(i);
            if (e.stateYxId > 0) {
                yxIds.insert(e.stateYxId);
            }
            if (e.currentYcId > 0) {
                ycIds.insert(e.currentYcId);
            }
        }
    }
    if (cfg != nullptr) {
        const WfTables &t = cfg->tables();
        for (int i = 0; i < t.digitals.size(); ++i) {
            if (t.digitals.at(i).YXSIGNALID > 0) {
                yxIds.insert(t.digitals.at(i).YXSIGNALID);
            }
        }
        for (int i = 0; i < t.bays.size(); ++i) {
            if (t.bays.at(i).BAYWFLOCKYXID > 0) {
                yxIds.insert(t.bays.at(i).BAYWFLOCKYXID);
            }
        }
        QSet<qint64> exprNums;
        for (int i = 0; i < t.rules.size(); ++i) {
            harvestFormulaNumbers(t.rules.at(i).WFEXP, &exprNums);
        }
        for (auto it = exprNums.constBegin(); it != exprNums.constEnd(); ++it) {
            yxIds.insert(*it);
            ycIds.insert(*it);
        }
    }
    for (auto it = yxIds.constBegin(); it != yxIds.constEnd(); ++it) {
        PointState st;
        if (view.readDigital(*it, &st)) {
            snap->setDigital(*it, st.value, st.quality);
        }
    }
    for (auto it = ycIds.constBegin(); it != ycIds.constEnd(); ++it) {
        PointState st;
        if (view.readAnalog(*it, &st)) {
            snap->setAnalog(*it, st.value, st.quality);
        }
    }
    return snap;
}

}  // namespace

CompositeChecker::CompositeChecker(Checker *primary, Checker *secondary)
    : m_primary(primary),
      m_secondary(secondary),
      m_secondaryGuard(new Checker *(secondary)) {}

CompositeChecker::~CompositeChecker() {
    if (m_secondaryGuard) {
        *m_secondaryGuard = nullptr;
    }
}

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

    struct CallFrame {
        bool inPrimarySync = true;
        bool syncTriggered = false;
        CheckResult syncFirst;
        std::shared_ptr<StateView> asyncView;
    };
    const std::shared_ptr<CallFrame> frame(new CallFrame());
    const std::shared_ptr<Checker *> secGuard = m_secondaryGuard;

    // 预先在 view 有效期内准备独立只读断面副本，彻底消除异步回调捕获 &view 导致的悬空引用 UAF。
    frame->asyncView = captureAsyncView(view, request, m_secondary);

    m_primary->check(request, view,
                     [request, frame, secGuard, done](const CheckResult &first) {
                         if (frame->inPrimarySync) {
                             frame->syncTriggered = true;
                             frame->syncFirst = first;
                             return;
                         }
                         if (!first.allowed || first.wfResult != WfResultPassed) {
                             done(first);
                             return;
                         }
                         Checker *secondary = secGuard ? *secGuard : nullptr;
                         if (secondary == nullptr || !frame->asyncView) {
                             CheckResult unavailable;
                             unavailable.allowed = false;
                             unavailable.wfResult = WfResultUnavailable;
                             unavailable.source = CheckSource::Config;
                             unavailable.message =
                                 QCoreApplication::translate("arp::wf::CompositeChecker",
                                                             "组合校验器已释放，取消后续校验");
                             unavailable.cause = unavailable.message;
                             done(unavailable);
                             return;
                         }
                         secondary->check(request, *frame->asyncView, done);
                     });
    frame->inPrimarySync = false;
    if (frame->syncTriggered) {
        frame->asyncView.reset();
        if (!frame->syncFirst.allowed || frame->syncFirst.wfResult != WfResultPassed) {
            done(frame->syncFirst);
            return;
        }
        m_secondary->check(request, view, done);
    }
}

}  // namespace wf
}  // namespace arp
