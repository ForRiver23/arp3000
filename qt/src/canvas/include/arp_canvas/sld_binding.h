#ifndef ARP_CANVAS_SLD_BINDING_H
#define ARP_CANVAS_SLD_BINDING_H

#include "arp_canvas/canvas_scene_data.h"
#include "arp_canvas/decision_policy_codec.h"

#include <QHash>
#include <QList>
#include <QString>

namespace arp {
namespace canvas {

/* 实时库中点的补充信息：来自 RTDIGITAL、RTANALOG 与策略表，由调用方装入。 */
struct DigitalPointInfo {
    DigitalPointInfo();

    qint64 pointType;
    qint64 closedPointId;
    qint64 openPointId;
};

struct AnalogLimits {
    AnalogLimits();

    bool hasTop;
    double top;
    bool hasBottom;
    double bottom;
};

struct RuntimeCatalog {
    QHash<qint64, DigitalPointInfo> digital;
    QHash<qint64, AnalogLimits> analog;
    /* SYMBOLGRPPOLICYINFO 的 POLID → REMARK 原文。 */
    QHash<qint64, QString> remarkByPolicy;
    /* 图元 → 挂牌遥信点（挂牌不改颜色，单独标志）。 */
    QHash<QString, qint64> tagPointByElement;
};

enum class RuntimeKind {
    Unbound,
    Switch,
    Indicator,
    Telemetry
};

/* 一个图元在运行时要读哪些点、用哪套策略。画面进入时编译一次。 */
struct ElementBinding {
    ElementBinding();

    QString elementId;
    RuntimeKind kind;
    bool doublePoint;
    qint64 closedPointId;
    qint64 openPointId;
    qint64 analogPointId;
    qint64 tagPointId;
    AnalogLimits limits;
    QList<DecisionStateEffect> states;
};

/* 把画面内容编译成绑定表。图形种类 1、2、3（断路器、隔离开关、接地刀闸）为开关类。 */
QList<ElementBinding> compileBindings(const CanvasSceneData &scene, const RuntimeCatalog &catalog);

} // namespace canvas
} // namespace arp

#endif
