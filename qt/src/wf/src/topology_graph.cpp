#include "arp/wf/topology_graph.h"

#include "arp/wf/state_view.h"

#include <QQueue>

namespace arp {
namespace wf {

namespace {

const double kClosedThreshold = 0.5;

qint64 otherEnd(const TopoEdge &edge, qint64 nodeId) {
    return edge.nodeA == nodeId ? edge.nodeB : edge.nodeA;
}

}  // namespace

TopologyGraph::TopologyGraph() {}

void TopologyGraph::clear() {
    m_nodes.clear();
    m_edges.clear();
    m_nodeIndex.clear();
    m_edgeIndex.clear();
    m_edgeByEquip.clear();
    m_edgeByDigital.clear();
    m_adjacency.clear();
}

void TopologyGraph::addNode(const TopoNode &node) {
    if (node.nodeId <= 0) {
        return;
    }
    const auto it = m_nodeIndex.constFind(node.nodeId);
    if (it != m_nodeIndex.constEnd()) {
        m_nodes[it.value()] = node;
        return;
    }
    const int idx = m_nodes.size();
    m_nodes.append(node);
    m_nodeIndex.insert(node.nodeId, idx);
}

void TopologyGraph::addEdge(const TopoEdge &edge) {
    if (edge.edgeId <= 0 || edge.nodeA <= 0 || edge.nodeB <= 0) {
        return;
    }
    const int idx = m_edges.size();
    m_edges.append(edge);
    m_edgeIndex.insert(edge.edgeId, idx);
    if (edge.equipId > 0) {
        m_edgeByEquip.insert(edge.equipId, idx);
    }
    if (edge.stateYxId > 0) {
        m_edgeByDigital.insert(edge.stateYxId, idx);
    }
    m_adjacency[edge.nodeA].append(idx);
    if (edge.nodeB != edge.nodeA) {
        m_adjacency[edge.nodeB].append(idx);
    }
}

const TopoNode *TopologyGraph::findNode(qint64 nodeId) const {
    const auto it = m_nodeIndex.constFind(nodeId);
    return it == m_nodeIndex.constEnd() ? nullptr : &m_nodes.at(it.value());
}

const TopoEdge *TopologyGraph::findEdge(qint64 edgeId) const {
    const auto it = m_edgeIndex.constFind(edgeId);
    return it == m_edgeIndex.constEnd() ? nullptr : &m_edges.at(it.value());
}

const TopoEdge *TopologyGraph::findEdgeByEquip(qint64 equipId) const {
    const auto it = m_edgeByEquip.constFind(equipId);
    return it == m_edgeByEquip.constEnd() ? nullptr : &m_edges.at(it.value());
}

const TopoEdge *TopologyGraph::findEdgeByDigital(qint64 stateYxId) const {
    const auto it = m_edgeByDigital.constFind(stateYxId);
    return it == m_edgeByDigital.constEnd() ? nullptr : &m_edges.at(it.value());
}

bool TopologyGraph::sourceUnknown(const TopoNode &node, const StateView &view) const {
    if (node.kind != TopoNodeKind::Source || node.liveYxId <= 0) {
        return false;
    }
    PointState st;
    return !view.readDigital(node.liveYxId, &st) || !st.usable;
}

bool TopologyGraph::sourceActive(const TopoNode &node, const StateView &view) const {
    if (node.kind != TopoNodeKind::Source) {
        return false;
    }
    if (node.liveYxId > 0) {
        PointState st;
        // 故障安全：带电遥信缺失或品质不可用时按可能带电保守处理，绝不按无电放行。
        if (!view.readDigital(node.liveYxId, &st) || !st.usable) {
            return true;
        }
        return st.value > kClosedThreshold;
    }
    return node.alwaysEnergized;
}

bool TopologyGraph::edgeConductive(const TopoEdge &edge, const TopoState &state) const {
    return state.edgeClosed.value(edge.edgeId, false);
}

bool TopologyGraph::nodeDirectlyGrounded(const TopoNode &node,
                                         const QSet<qint64> &groundedEquipIds) const {
    if (node.kind == TopoNodeKind::Ground) {
        return true;
    }
    return node.equipId > 0 && groundedEquipIds.contains(node.equipId);
}

QList<int> TopologyGraph::incidentEdges(qint64 nodeId) const {
    return m_adjacency.value(nodeId);
}

TopoState TopologyGraph::evaluate(const StateView &view,
                                  const QSet<qint64> &groundedEquipIds) const {
    TopoState state;
    for (int i = 0; i < m_nodes.size(); ++i) {
        const TopoNode &node = m_nodes.at(i);
        const qint64 id = node.nodeId;
        state.nodeEnergized.insert(id, false);
        state.nodeGrounded.insert(id, false);
        state.nodeUnknown.insert(id, sourceUnknown(node, view));
    }

    // 1. 读全部支路当前闭合状态与品质有效性。
    for (int i = 0; i < m_edges.size(); ++i) {
        const TopoEdge &edge = m_edges.at(i);
        if (edge.normallyClosed || edge.kind == TopoEdgeKind::Transformer ||
            edge.kind == TopoEdgeKind::Wire ||
            (edge.kind == TopoEdgeKind::Fuse && edge.stateYxId <= 0)) {
            state.edgeClosed.insert(edge.edgeId, true);
            state.edgeUnknown.insert(edge.edgeId, false);
            continue;
        }
        if (edge.stateYxId <= 0) {
            state.edgeClosed.insert(edge.edgeId, false);
            state.edgeUnknown.insert(edge.edgeId, true);
            continue;
        }
        PointState st;
        if (!view.readDigital(edge.stateYxId, &st) || !st.usable) {
            state.edgeClosed.insert(edge.edgeId, false);
            state.edgeUnknown.insert(edge.edgeId, true);
            continue;
        }
        state.edgeClosed.insert(edge.edgeId, st.value > kClosedThreshold);
        state.edgeUnknown.insert(edge.edgeId, false);
    }

    // 2. 带电岛 BFS：从所有活跃电源节点出发，沿闭合非接地刀闸支路传播（合位地刀亦传导便于检测短路）。
    QQueue<qint64> queue;
    for (int i = 0; i < m_nodes.size(); ++i) {
        const TopoNode &node = m_nodes.at(i);
        if (sourceActive(node, view)) {
            state.nodeEnergized.insert(node.nodeId, true);
            queue.enqueue(node.nodeId);
        }
    }
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (!edgeConductive(edge, state)) {
                continue;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (!state.nodeEnergized.value(nxt, false)) {
                state.nodeEnergized.insert(nxt, true);
                queue.enqueue(nxt);
            }
        }
    }

    // 3. 接地岛 BFS：大地节点 + 挂有临时接地线牌的节点/设备两端 + 合位接地刀闸相连节点。
    QQueue<qint64> gQueue;
    auto markGrounded = [&state, &gQueue](qint64 nodeId) {
        if (nodeId > 0 && !state.nodeGrounded.value(nodeId, false)) {
            state.nodeGrounded.insert(nodeId, true);
            gQueue.enqueue(nodeId);
        }
    };
    for (int i = 0; i < m_nodes.size(); ++i) {
        const TopoNode &node = m_nodes.at(i);
        if (nodeDirectlyGrounded(node, groundedEquipIds)) {
            markGrounded(node.nodeId);
        }
    }
    for (int i = 0; i < m_edges.size(); ++i) {
        const TopoEdge &edge = m_edges.at(i);
        if (edge.equipId > 0 && groundedEquipIds.contains(edge.equipId)) {
            markGrounded(edge.nodeA);
            markGrounded(edge.nodeB);
        }
        if (edge.kind == TopoEdgeKind::GroundSwitch && edgeConductive(edge, state)) {
            markGrounded(edge.nodeA);
            markGrounded(edge.nodeB);
        }
    }
    while (!gQueue.isEmpty()) {
        const qint64 cur = gQueue.dequeue();
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (!edgeConductive(edge, state)) {
                continue;
            }
            markGrounded(otherEnd(edge, cur));
        }
    }

    // 4. 检测带电接地短路冲突节点。
    for (int i = 0; i < m_nodes.size(); ++i) {
        const qint64 id = m_nodes.at(i).nodeId;
        if (state.nodeEnergized.value(id, false) && state.nodeGrounded.value(id, false)) {
            state.hasShortCircuit = true;
            state.faultNodes.append(id);
        }
    }
    return state;
}

bool TopologyGraph::hasAlternateClosedPath(qint64 nodeA, qint64 nodeB, qint64 ignoreEdgeId,
                                           const TopoState &state) const {
    if (nodeA <= 0 || nodeB <= 0) {
        return false;
    }
    if (nodeA == nodeB) {
        return true;
    }
    QSet<qint64> visited;
    QQueue<qint64> queue;
    visited.insert(nodeA);
    queue.enqueue(nodeA);
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (edge.edgeId == ignoreEdgeId || !edgeConductive(edge, state) ||
                edge.kind == TopoEdgeKind::GroundSwitch) {
                continue;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (nxt == nodeB) {
                return true;
            }
            if (!visited.contains(nxt)) {
                visited.insert(nxt);
                queue.enqueue(nxt);
            }
        }
    }
    return false;
}

bool TopologyGraph::reachesLoadOrClosedBreaker(qint64 startNode, qint64 ignoreEdgeId,
                                               const TopoState &state) const {
    if (startNode <= 0) {
        return false;
    }
    QSet<qint64> visited;
    QQueue<qint64> queue;
    visited.insert(startNode);
    queue.enqueue(startNode);
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        const TopoNode *node = findNode(cur);
        if (node != nullptr && node->kind == TopoNodeKind::Load) {
            return true;
        }
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (edge.edgeId == ignoreEdgeId || !edgeConductive(edge, state) ||
                edge.kind == TopoEdgeKind::GroundSwitch) {
                continue;
            }
            if (edge.kind == TopoEdgeKind::Breaker || edge.kind == TopoEdgeKind::LoadSwitch ||
                edge.kind == TopoEdgeKind::Transformer) {
                return true;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (!visited.contains(nxt)) {
                visited.insert(nxt);
                queue.enqueue(nxt);
            }
        }
    }
    return false;
}

bool TopologyGraph::reachesLiveSource(qint64 startNode, qint64 ignoreEdgeId, const TopoState &state,
                                      const StateView &view) const {
    if (startNode <= 0) {
        return false;
    }
    QSet<qint64> visited;
    QQueue<qint64> queue;
    visited.insert(startNode);
    queue.enqueue(startNode);
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        const TopoNode *node = findNode(cur);
        if (node != nullptr && sourceActive(*node, view)) {
            return true;
        }
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (edge.edgeId == ignoreEdgeId || !edgeConductive(edge, state) ||
                edge.kind == TopoEdgeKind::GroundSwitch) {
                continue;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (!visited.contains(nxt)) {
                visited.insert(nxt);
                queue.enqueue(nxt);
            }
        }
    }
    return false;
}

bool TopologyGraph::hasUnknownEdgeNear(qint64 startNode, const TopoState &state,
                                       qint64 *unknownYxId) const {
    if (startNode <= 0) {
        return false;
    }
    QSet<qint64> visited;
    QQueue<qint64> queue;
    visited.insert(startNode);
    queue.enqueue(startNode);
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        if (state.nodeUnknown.value(cur, false)) {
            const TopoNode *node = findNode(cur);
            if (unknownYxId != nullptr) {
                *unknownYxId = (node != nullptr) ? node->liveYxId : 0;
            }
            return true;
        }
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (state.edgeUnknown.value(edge.edgeId, false)) {
                if (unknownYxId != nullptr) {
                    *unknownYxId = edge.stateYxId;
                }
                return true;
            }
            if (!edgeConductive(edge, state)) {
                continue;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (!visited.contains(nxt)) {
                visited.insert(nxt);
                queue.enqueue(nxt);
            }
        }
    }
    return false;
}

bool TopologyGraph::sideIsGrounded(qint64 startNode, qint64 ignoreEdgeId, const TopoState &state,
                                   const QSet<qint64> &groundedEquipIds) const {
    if (startNode <= 0) {
        return false;
    }
    QSet<qint64> visited;
    QQueue<qint64> queue;
    visited.insert(startNode);
    queue.enqueue(startNode);
    while (!queue.isEmpty()) {
        const qint64 cur = queue.dequeue();
        const TopoNode *node = findNode(cur);
        if (node != nullptr && nodeDirectlyGrounded(*node, groundedEquipIds)) {
            return true;
        }
        const QList<int> adj = incidentEdges(cur);
        for (int i = 0; i < adj.size(); ++i) {
            const TopoEdge &edge = m_edges.at(adj.at(i));
            if (edge.edgeId == ignoreEdgeId) {
                continue;
            }
            if (edge.equipId > 0 && groundedEquipIds.contains(edge.equipId)) {
                return true;
            }
            if (!edgeConductive(edge, state)) {
                continue;
            }
            if (edge.kind == TopoEdgeKind::GroundSwitch) {
                return true;
            }
            const qint64 nxt = otherEnd(edge, cur);
            if (!visited.contains(nxt)) {
                visited.insert(nxt);
                queue.enqueue(nxt);
            }
        }
    }
    return false;
}

}  // namespace wf
}  // namespace arp
