#ifndef ARP_CANVAS_SCENE_ASSOCIATION_H
#define ARP_CANVAS_SCENE_ASSOCIATION_H

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/element_decision.h"

#include <QHash>
#include <QList>
#include <QString>

namespace arp {
namespace canvas {

/* 关联检查发现的问题。elementId 是要在画布上定位的图元。VoltageConflict 由电压等级识别给出
 * （voltage_inference.h），组态工具的关联检查一并列出。 */
enum class AssociationProblem {
    Unbound,
    PointMissing,
    PointSharedBySwitches,
    ControlSignalBayMismatch,
    VoltageConflict
};

struct AssociationIssue {
    AssociationProblem problem = AssociationProblem::Unbound;
    QString elementId;
    QString detail;
};

/* 点表索引：每类点的点号 → 间隔号。由调用方从 RTDIGITAL、RTCONTROL 等装入，检查时不直接访问数据库。 */
class PointIndex {
public:
    void addPoint(PointTableKind kind, qint64 signalId, qint64 bayId);
    bool contains(PointTableKind kind, qint64 signalId) const;
    /* 点存在时返回真并给出间隔号。 */
    bool bayOf(PointTableKind kind, qint64 signalId, qint64 *bayId) const;

private:
    QHash<int, QHash<qint64, qint64> > m_bays;
};

/* 图元能接受的点表。开关类（图形种类 1、2、3）只接遥信；四遥显示各接自己的点表。 */
bool bindingAllowed(const CanvasElement &element, PointTableKind kind, QString *reason);

/* 图元必须有绑点：开关类、运行状态类与四遥显示类。纯装饰的母线、线段不要求。 */
bool requiresBinding(const CanvasElement &element);

/* 把绑点写进画布。运行状态类点（节点、装置、系统参数）的装置号记 0。返回是否有改动。调用方已做类型检查。 */
bool applyPointBinding(CanvasSceneData &data, const PointBinding &binding);

/* 决策信号：写图元的决策配置，并把信号写成绑点。返回是否有改动。 */
bool applyDecisionSignal(CanvasSceneData &data,
                         const QString &elementId,
                         const ElementDecisionConfig &decision,
                         const PointBinding &binding);

/* 关联检查：未关联、点不存在、同一点被多个开关关联、遥控与遥信不在同一间隔。
 * 同一设备（装置号相同）的遥控和遥信，间隔号不同即为问题，问题记在遥控图元上。 */
QList<AssociationIssue> checkAssociations(const CanvasSceneData &data, const PointIndex &index);

} // namespace canvas
} // namespace arp

#endif
