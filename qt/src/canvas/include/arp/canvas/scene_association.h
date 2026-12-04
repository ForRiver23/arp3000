#ifndef ARP_CANVAS_SCENE_ASSOCIATION_H
#define ARP_CANVAS_SCENE_ASSOCIATION_H

#include "arp/canvas/export.h"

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
class ARP_CANVAS_EXPORT PointIndex {
public:
    void addPoint(PointTableKind kind, qint64 signalId, qint64 bayId);
    bool contains(PointTableKind kind, qint64 signalId) const;
    /* 点存在时返回真并给出间隔号。 */
    bool bayOf(PointTableKind kind, qint64 signalId, qint64 *bayId) const;

private:
    QHash<int, QHash<qint64, qint64> > m_bays;
};

/* 图元能接受的点表。开关类（图形种类 1、2、3）只接遥信；四遥显示各接自己的点表；
 * 无源一次设备（isPassiveEquipment）什么点都不接。 */
ARP_CANVAS_EXPORT bool bindingAllowed(const CanvasElement &element, PointTableKind kind, QString *reason);

/* 无源一次设备：变压器（双绕组、三绕组、站用变、接地变、有载调压）、母线、电流互感器、电压互感器、
 * 避雷器、电容器、电抗器、馈线、地线。没有自己的状态，不关联数据点，颜色按接线识别的电压等级
 * （用户 2026-11-17「这类都无需关联数据绑定，只关联高低压两侧接线用于颜色确定」）。 */
ARP_CANVAS_EXPORT bool isPassiveEquipment(qint64 graId);

/* 新能源动态元件的两路遥测叫什么：主测点（SOC、出力、风向、辐照度）和辅助测点（储能的充放电功率、
 * 风向的风速；别的种类没有辅助测点，返回空串）。量程叫什么（光伏、风机是额定容量，日照是量程，
 * 储能 SOC 是额定功率；风向不用量程，返回空串）。 */
ARP_CANVAS_EXPORT QString gaugeMainTitle(qint64 graId);
ARP_CANVAS_EXPORT QString gaugeAuxTitle(qint64 graId);
ARP_CANVAS_EXPORT QString gaugeScaleTitle(qint64 graId);

/* 控制点的通道（用户 2026-11-17「遥控遥调元件没有区分通道」）：RTCONTROL.CONTROLTYPE 0～3 是遥控
 * （单点、双点、Modbus 线圈 / 寄存器），4～7 是遥调（归一化、标度化、浮点设点，步调节），与 scada 的
 * control_type 一致。遥控元件只接遥控通道，遥调元件只接遥调通道和遥设点，其余图元不分。 */
enum class ControlChannel { Any, Switching, Regulating };
ARP_CANVAS_EXPORT bool controlTypeIsRegulating(qint64 controlType);
ARP_CANVAS_EXPORT ControlChannel controlChannelFor(qint64 graId);
/* 控制点能不能绑到这种图元；不能时 reason 写原因。controlType 是该点的 RTCONTROL.CONTROLTYPE。 */
ARP_CANVAS_EXPORT bool controlChannelAllowed(qint64 graId, qint64 controlType, QString *reason);

/* 图元必须有绑点：开关类、运行状态类与四遥显示类。纯装饰的母线、线段不要求。 */
ARP_CANVAS_EXPORT bool requiresBinding(const CanvasElement &element);

/* 关联遥信时名称跟着写成信号描述的图元（用户 2026-11-17，2026-11-23「光字牌也是拖动时将描述
 * 展示在光字牌」）：光字牌、信号灯、软压板、硬压板、投入退出。拖到画面上、属性窗里选点、
 * 信号关联面板都这样。 */
ARP_CANVAS_EXPORT bool takesSignalDescription(qint64 graId);

/* 把绑点写进画布。运行状态类点（节点、装置、系统参数）的装置号记 0。返回是否有改动。调用方已做类型检查。 */
ARP_CANVAS_EXPORT bool applyPointBinding(CanvasSceneData &data, const PointBinding &binding);

/* 决策信号：写图元的决策配置，并把信号写成绑点。返回是否有改动。 */
ARP_CANVAS_EXPORT bool applyDecisionSignal(CanvasSceneData &data,
                         const QString &elementId,
                         const ElementDecisionConfig &decision,
                         const PointBinding &binding);

/* 关联检查：未关联、点不存在、同一点被多个开关关联、遥控与遥信不在同一间隔。
 * 同一设备（装置号相同）的遥控和遥信，间隔号不同即为问题，问题记在遥控图元上。 */
ARP_CANVAS_EXPORT QList<AssociationIssue> checkAssociations(const CanvasSceneData &data, const PointIndex &index);

} // namespace canvas
} // namespace arp

#endif
