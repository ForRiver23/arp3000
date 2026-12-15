#ifndef ARP_WF_TOPOLOGY_GRAPH_H
#define ARP_WF_TOPOLOGY_GRAPH_H

#include "arp/wf/export.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace wf {

class StateView;

// 一次电气拓扑节点种类（纯图论抽象，与图形界面解耦，可由 arp_canvas 接线图或配置导入构建）。
enum class TopoNodeKind {
    Bus,     // 母线 / 电气连接点
    Source,  // 电源 / 进线 / 发电机 / 上级来电侧
    Load,    // 出线负荷 / 电容器 / 站用负荷
    Ground   // 大地（接地点）
};

// 一次电气拓扑支路种类。
enum class TopoEdgeKind {
    Breaker,       // 断路器（可切断负荷电流）
    LoadSwitch,    // 负荷开关（可开断正常负荷电流；合闸仍严禁带接地或非同期并列）
    Disconnector,  // 隔离开关/刀闸（严禁带负荷拉合，等电位旁通除外）
    Fuse,          // 熔断器（无遥信时默认完好导通；有遥信时 0 表示熔断隔离下游；跌落式严禁带负荷拉合）
    GroundSwitch,  // 接地刀闸（严禁带电合闸；合位引入接地岛）
    Transformer,   // 变压器/电抗器/常通支路（双向传导带电与负荷）
    Wire           // 导线/母联桥接常通支路
};

struct TopoNode {
    qint64 nodeId = 0;
    QString name;
    TopoNodeKind kind = TopoNodeKind::Bus;
    qint64 equipId = 0;        // 可选关联 CFGEQUIP.EQUIPID（用于识别挂在母线/节点上的临时接地线牌）
    qint64 liveYxId = 0;       // 可选带电/有压遥信（>0 时与 StateView 联合判源是否带电）
    bool alwaysEnergized = false;  // 固定来电源（liveYxId <= 0 时按此决定是否带电）
};

struct TopoEdge {
    qint64 edgeId = 0;
    qint64 equipId = 0;  // CFGEQUIP.EQUIPID
    QString name;
    TopoEdgeKind kind = TopoEdgeKind::Breaker;
    qint64 nodeA = 0;
    qint64 nodeB = 0;
    qint64 stateYxId = 0;       // 位置遥信 RTDIGITAL.YXSIGNALID（常通支路为 0）
    bool normallyClosed = false;  // 变压器/导线常通，不读遥信
    qint64 currentYcId = 0;     // 可选电流遥测（有效且超阈值时直接判带负荷）
};

// 一次实时断面上的电气拓扑推演快照（带电着色、接地岛、负荷可达与未知态）。
struct TopoState {
    QHash<qint64, bool> nodeEnergized;
    QHash<qint64, bool> nodeGrounded;
    QHash<qint64, bool> nodeUnknown;
    QHash<qint64, bool> edgeClosed;
    QHash<qint64, bool> edgeUnknown;
    bool hasShortCircuit = false;
    QList<qint64> faultNodes;
};

// 一次电气拓扑图与连通性分析引擎（纯 Qt5::Core）。
class ARP_WF_EXPORT TopologyGraph {
public:
    TopologyGraph();

    void clear();
    void addNode(const TopoNode &node);
    void addEdge(const TopoEdge &edge);

    const QList<TopoNode> &nodes() const { return m_nodes; }
    const QList<TopoEdge> &edges() const { return m_edges; }

    const TopoNode *findNode(qint64 nodeId) const;
    const TopoEdge *findEdge(qint64 edgeId) const;
    const TopoEdge *findEdgeByEquip(qint64 equipId) const;
    const TopoEdge *findEdgeByDigital(qint64 stateYxId) const;

    // 计算当前断面下的带电岛与接地岛；groundedEquipIds 为挂有「临时接地线」牌的设备集合。
    TopoState evaluate(const StateView &view,
                       const QSet<qint64> &groundedEquipIds = QSet<qint64>()) const;

    // 忽略 ignoreEdgeId 后，nodeA 与 nodeB 是否仍通过闭合支路连通（用于双母线等电位倒母线旁通判别）。
    bool hasAlternateClosedPath(qint64 nodeA, qint64 nodeB, qint64 ignoreEdgeId,
                                const TopoState &state) const;

    // 忽略 ignoreEdgeId 后，从 startNode 出发经闭合支路能否到达负荷/变压器/合位断路器（负荷侧判据）。
    bool reachesLoadOrClosedBreaker(qint64 startNode, qint64 ignoreEdgeId,
                                    const TopoState &state) const;

    // 忽略 ignoreEdgeId 后，从 startNode 出发经闭合支路能否到达带电电源节点。
    bool reachesLiveSource(qint64 startNode, qint64 ignoreEdgeId, const TopoState &state,
                           const StateView &view) const;

    // 从 startNode 出发在无视开关分合的连通区域内是否存在遥信品质不可用/缺失的支路（fail-safe 检查）。
    bool hasUnknownEdgeNear(qint64 startNode, const TopoState &state, qint64 *unknownYxId) const;

    // 返回单侧节点所在闭合岛是否带接地（忽略 ignoreEdgeId）。
    bool sideIsGrounded(qint64 startNode, qint64 ignoreEdgeId, const TopoState &state,
                        const QSet<qint64> &groundedEquipIds) const;

private:
    bool sourceUnknown(const TopoNode &node, const StateView &view) const;
    bool sourceActive(const TopoNode &node, const StateView &view) const;
    bool edgeConductive(const TopoEdge &edge, const TopoState &state) const;
    bool nodeDirectlyGrounded(const TopoNode &node, const QSet<qint64> &groundedEquipIds) const;
    QList<int> incidentEdges(qint64 nodeId) const;

    QList<TopoNode> m_nodes;
    QList<TopoEdge> m_edges;
    QHash<qint64, int> m_nodeIndex;
    QHash<qint64, int> m_edgeIndex;
    QHash<qint64, int> m_edgeByEquip;
    QHash<qint64, int> m_edgeByDigital;
    QHash<qint64, QList<int> > m_adjacency;
};

}  // namespace wf
}  // namespace arp

#endif
