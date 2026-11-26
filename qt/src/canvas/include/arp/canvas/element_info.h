#ifndef ARP_CANVAS_ELEMENT_INFO_H
#define ARP_CANVAS_ELEMENT_INFO_H

#include "arp/canvas/export.h"

#include "arp/canvas/sld_decision.h"

#include <QDateTime>
#include <QList>
#include <QString>

namespace arp {
namespace canvas {

class CanvasSceneData;
class SldRefresher;
struct RuntimeCatalog;

/* 悬停信息卡里一个关联信号（docs/ui/sld-runtime.md 第 6 节）。 */
struct ElementSignalInfo {
    // 角色：位置、合位、分位、遥控、遥设、数据关联、隐藏关联。
    QString role;
    QString name;
    // 当前值（遥测带单位）；hasReading 为假时没有读数（遥控、遥设，或刷新器还没读到）。
    QString value;
    bool hasReading = false;
    Credibility credibility = Credibility::Normal;
    // 人工操作：0 没有、1 置数、2 封锁（断面品质的 Substituted、Blocked 位）。
    int manual = 0;
    // 时标，没有读数时无效。
    QDateTime time;
};

/* 信息卡里一条未确认告警（由运行程序按告警窗的数据填，与告警分级同源）。 */
struct ElementAlarmInfo {
    QString level;
    QDateTime time;
    QString text;
    // 事故级（告警窗「事故」页签）：信息卡里用告警色。
    bool accident = false;
};

/* 图元的悬停信息卡内容。没有关联信号（lines 为空）时不弹卡。 */
struct ElementInfo {
    QString elementId;
    // 设备名：关联了一次设备时取设备名称，否则取图元名称。
    QString name;
    QString site;
    QString bay;
    // 开关位置（合、分、不定）；不是开关或没有读数时为空。
    QString position;
    QList<ElementSignalInfo> lines;
    bool tagged = false;
    QString tagText;
    QList<ElementAlarmInfo> alarms;
    // 关联的遥信点（合位、分位、隐藏关联），运行程序按它们找未确认告警。
    QList<qint64> digitalIds;
    // 关联的遥测点（数据关联），运行程序按它和 digitalIds 找人工操作的记录。
    QList<qint64> analogIds;
    // 人工置数、封锁的说明（谁、什么时候起），由运行程序按 scada 的本机记录填；没有时为空。
    QString manualNote;
};

/* 品质的说法：正常、中断、无效、过期。 */
ARP_CANVAS_EXPORT QString credibilityText(Credibility credibility);
/* 一行信号的品质：人工置数、封锁时写「置数」「封锁」，否则同 credibilityText。 */
ARP_CANVAS_EXPORT QString qualityText(const ElementSignalInfo &line);

/* 按画面、运行目录和刷新器最近一次读数拼出图元的信息卡内容。refresher 为空时只有名称、没有读数。
 * 图元不存在时返回的 lines 为空。 */
ARP_CANVAS_EXPORT ElementInfo describeElement(const CanvasSceneData &scene, const RuntimeCatalog &catalog,
                            const SldRefresher *refresher, const QString &elementId);

}  // namespace canvas
}  // namespace arp

#endif
