#ifndef ARP_CANVAS_SLD_BINDING_H
#define ARP_CANVAS_SLD_BINDING_H

#include "arp/canvas/analog_text.h"
#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/decision_policy_codec.h"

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
    /* RTANALOG.ALARMFLASHFLAG：越限时数值闪烁（告警分级：越限闪烁、响 3 遍）。 */
    bool flash;
};

/* 挂牌标志（SIGNDATA 中本画面、未停用的行）。坐标是挂牌在画面上的位置。 */
struct TagMark {
    TagMark();

    double x;
    double y;
    qint64 signType;
    QString text;
};

struct RuntimeCatalog {
    QHash<qint64, DigitalPointInfo> digital;
    QHash<qint64, AnalogLimits> analog;
    /* SYMBOLGRPPOLICYINFO 的 POLID → REMARK 原文。 */
    QHash<qint64, QString> remarkByPolicy;
    /* 图元 → 挂牌遥信点（挂牌不改颜色，单独标志）。 */
    QHash<QString, qint64> tagPointByElement;
    /* 本画面的挂牌标志。图元的挂牌位置与标志坐标重合（容差 0.5）即挂牌，不依赖遥信点。 */
    QList<TagMark> tagMarks;
    /* RTDIGITAL.ALARMSIGNALTYPE：遥信的告警信号类型（事故、预告、告知）。没有键即空值，只进 COS。 */
    QHash<qint64, int> alarmSignalTypeByYx;
    /* RTDIGITAL.YXSIGNALNAME、RTANALOG.YCSIGNALNAME：鼠标停在图元上时显示的信号描述。 */
    QHash<qint64, QString> digitalNames;
    QHash<qint64, QString> analogNames;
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
    /* 挂牌标志与图元位置重合时为真，不依赖遥信点。 */
    bool staticTagged;
    AnalogLimits limits;
    QList<DecisionStateEffect> states;
    /* 数值量的显示格式（图元属性窗里配的）。 */
    AnalogTextFormat textFormat;
    /* 隐藏关联的遥信点：为 1（合）时图元不显示。0 表示没有。 */
    qint64 hidePointId;
};

/* 把画面内容编译成绑定表。图形种类 1、2、3（断路器、隔离开关、接地刀闸）为开关类。 */
QList<ElementBinding> compileBindings(const CanvasSceneData &scene, const RuntimeCatalog &catalog);

} // namespace canvas
} // namespace arp

#endif
