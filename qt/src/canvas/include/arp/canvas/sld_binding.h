#ifndef ARP_CANVAS_SLD_BINDING_H
#define ARP_CANVAS_SLD_BINDING_H

#include "arp/canvas/export.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/scene_data.h"
#include "arp/canvas/decision_policy_codec.h"

#include <QHash>
#include <QList>
#include <QString>

namespace arp {
namespace canvas {

/* 实时库中点的补充信息：来自 RTDIGITAL、RTANALOG 与策略表，由调用方装入。 */
struct ARP_CANVAS_EXPORT DigitalPointInfo {
    DigitalPointInfo();

    qint64 pointType;
    qint64 closedPointId;
    qint64 openPointId;
};

struct ARP_CANVAS_EXPORT AnalogLimits {
    AnalogLimits();

    bool hasTop;
    double top;
    bool hasBottom;
    double bottom;
    /* RTANALOG.ALARMFLASHFLAG：越限时数值闪烁（告警分级：越限闪烁、响 3 遍）。 */
    bool flash;
};

/* 挂牌标志（SIGNDATA 中本画面、未停用的行）。坐标是挂牌在画面上的位置。 */
struct ARP_CANVAS_EXPORT TagMark {
    TagMark();

    double x;
    double y;
    qint64 signType;
    QString text;
};

/* 点或设备所在的厂站、间隔（RTDIGITAL、RTANALOG 的 SITEID、BAYID；设备另见 EquipPlace）。 */
struct SignalPlace {
    qint64 siteId = 0;
    qint64 bayId = 0;
};

/* 一次设备：CFGEQUIP.EQUIPNAME、BAYID。 */
struct EquipPlace {
    QString name;
    qint64 bayId = 0;
};

struct RuntimeCatalog {
    QHash<qint64, DigitalPointInfo> digital;
    QHash<qint64, AnalogLimits> analog;
    /* SYMBOLGRPPOLICYINFO 的 (GRPID, POLID) → REMARK 原文；remarkByPolicy 作未带组号时的回退。 */
    QHash<quint64, QString> remarkByGroupPolicy;
    QHash<qint64, QString> remarkByPolicy;

    static quint64 policyKey(qint64 grpId, qint64 polId) {
        return (static_cast<quint64>(static_cast<quint32>(grpId)) << 32) |
               static_cast<quint64>(static_cast<quint32>(polId));
    }
    /* 图元 → 挂牌遥信点（挂牌不改颜色，单独标志）。 */
    QHash<QString, qint64> tagPointByElement;
    /* 本画面的挂牌标志。图元的挂牌位置与标志坐标重合（容差 0.5）即挂牌，不依赖遥信点。 */
    QList<TagMark> tagMarks;
    /* RTDIGITAL.ALARMSIGNALTYPE：遥信的告警信号类型（事故、预告、告知）。没有键即空值，只进 COS。 */
    QHash<qint64, int> alarmSignalTypeByYx;
    /* RTDIGITAL.YXSIGNALNAME、RTANALOG.YCSIGNALNAME：鼠标停在图元上时显示的信号描述。 */
    QHash<qint64, QString> digitalNames;
    QHash<qint64, QString> analogNames;
    /* 悬停信息卡用（docs/ui/sld-runtime.md 第 6
     * 节）：遥控、遥脉、遥设的描述（RTCONTROL.CTRLSIGNALNAME、
     * RTPOWER.YMSIGNALNAME、ARPSET.YSSIGNALNAME），遥测的单位（RTANALOG.SIGUNITNAMEID →
     * STDVALUNIT.VALUNITNAME），遥信关联的遥控（RTDIGITAL.LINKCTRLID），点和设备所在的厂站、间隔。
     */
    QHash<qint64, QString> controlNames;
    QHash<qint64, QString> powerNames;
    QHash<qint64, QString> setNames;
    QHash<qint64, QString> analogUnits;
    QHash<qint64, qint64> linkedControlByYx;
    /* 反向映射：由遥控/遥调点号查关联的状态遥信（RTDIGITAL.LINKCTRLID）与回读遥测（RTANALOG.LINKCTRLID）。 */
    QHash<qint64, qint64> linkedDigitalByCtrl;
    QHash<qint64, qint64> linkedAnalogByCtrl;
    QHash<qint64, SignalPlace> digitalPlaces;
    QHash<qint64, SignalPlace> analogPlaces;
    QHash<qint64, EquipPlace> equips;
    QHash<qint64, QString> siteNames;
    QHash<qint64, QString> bayNames;
    /* CFGBAY.SITEID：间隔所在的厂站。 */
    QHash<qint64, qint64> siteByBay;
};

enum class RuntimeKind {
    Unbound,
    Switch,
    Indicator,
    Telemetry,
    // 曲线、统计图元件：不经决策器，实时曲线按 chartPointIds 取样（SldRefresher::chartSampled）。
    Chart,
    // A/B 双网元件：closedPointId 是 A网遥信、openPointId 是 B网遥信，状态写进 DisplayState 的
    // netA、netB。
    DualNet,
    // 新能源动态元件：analogPointId 是主遥测、auxPointId 是辅助遥测，值写进 DisplayState 的
    // hasValue、value、text 和 hasAux、auxValue、auxText。
    Gauge,
    // 信号表格（用户 2026-11-23）：tablePointIds 是各行关联的遥测或遥信（tableDigital），
    // 每行的值写进 DisplayState 的 rowTexts、rowLamps，和别的图元一样经 stateChanged 送到画面。
    Table
};

/* 一个图元在运行时要读哪些点、用哪套策略。画面进入时编译一次。 */
struct ARP_CANVAS_EXPORT ElementBinding {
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
    /* 曲线元件：各条曲线关联的遥测（RTANALOG.YCSIGNALID，0 表示这条没关联），第一条没配时用图元的
     * 曲线关联。chartWindowMs 是实时曲线在画面上留多久的样（横轴范围），0 表示不在画面上取样
     * （历史曲线、统计图）；chartXMax 是横轴右端的刻度值，样点的横坐标按它往左排。 */
    QList<qint64> chartPointIds;
    qint64 chartWindowMs;
    double chartXMax;
    /* 新能源动态元件的辅助遥测（0 表示没有）和两路遥测的单位（STDVALUNIT.VALUNITNAME），
     * 写字时跟在值后面。 */
    qint64 auxPointId;
    QString unit;
    QString auxUnit;
    /* 信号表格各行的点（次序同表格的行），遥信表格为真时是遥信，否则是遥测。 */
    QList<qint64> tablePointIds;
    bool tableDigital;
};

/* 把画面内容编译成绑定表。图形种类 1、2、3（断路器、隔离开关、接地刀闸）为开关类。 */
ARP_CANVAS_EXPORT QList<ElementBinding> compileBindings(const SceneData &scene, const RuntimeCatalog &catalog);

} // namespace canvas
} // namespace arp

#endif
