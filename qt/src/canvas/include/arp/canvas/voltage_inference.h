#ifndef ARP_CANVAS_VOLTAGE_INFERENCE_H
#define ARP_CANVAS_VOLTAGE_INFERENCE_H

#include "arp/canvas/export.h"

#include "arp/canvas/canvas_scene_data.h"
#include "arp/canvas/scene_association.h"

#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

/* 一次设备在库里的电压等级：CFGEQUIP.EQUIPID → 千伏。由调用方从 CFGEQUIP.VOLTID →
 * STDVOLTAGETYPE.VOLTAGEID 取 VOLTAGENAME 解析后装入，识别时不访问数据库。 */
typedef QHash<qint64, double> EquipVoltageMap;

/* STDVOLTAGETYPE.VOLTAGENAME 解析成千伏：取名称里的第一个数，后面跟 kV、千伏（不分大小写）按千伏，
 * 跟 V、伏按伏，不带单位按千伏。「35kV」→ 35，「400V」→ 0.4，「110」→ 110。解析不出返回 0。 */
ARP_CANVAS_EXPORT double parseVoltageName(const QString &name);

/* 电压等级的来源，优先级从高到低：手工 > 所关联设备在库里的 > 沿接线传来的 > 按位置。
 * Wiring：沿接线从电压已知的图元传过来（经开关、互感器、避雷器等，遇变压器为止）；
 * Position：没接到电压已知的设备，位于最近一台变压器上方取高压侧，下方取低压侧。 */
enum class VoltageSource {
    None,       // 没识别出来，图元上原来的值不动
    Manual,     // 属性窗里手工指定（voltageAuto 或 lowVoltageAuto 为假）
    Equipment,  // 图元关联的设备在库里的电压等级
    Wiring,     // 沿接线传来
    Position    // 按位置
};

/* 一侧的识别结果。fromElementId：Wiring 时是电压所来自的那个图元，Position 时是那台变压器；
 * fromLowSide 为真表示取的是那个图元（变压器）低压侧的电压。 */
struct VoltageSide {
    double kv = 0.0;
    VoltageSource source = VoltageSource::None;
    QString fromElementId;
    bool fromLowSide = false;
};

/* 一个一次设备图元的识别结果。变压器 high 是高压侧（端子 0），low 是低压侧（端子 1，三绕组再看端子
 * 2）；别的图元只用 high。 */
struct VoltageResult {
    VoltageSide high;
    VoltageSide low;
};

struct VoltageReport {
    // 按图元 id；只有一次设备（有端子、不是基本图形的图元）。
    QHash<QString, VoltageResult> results;
    // 电压等级冲突（problem 为 VoltageConflict），elementId 是要定位的图元，detail 是说明。
    QList<AssociationIssue> issues;
};

/*
 * 按接线识别一次设备的电压等级（docs/ui/studio-frame.md 4.2「电压等级」）。
 * 连在一起的判断：画布连线（CanvasWire）、两个图元的端子重合、端子落在母线上。变压器的每个端子各自
 * 成段，电压不穿过变压器；其余图元的端子都算同一段。
 * 一段里的电压来源：手工指定的图元（变压器低压侧手工指定的也算）和关联设备在库里有电压等级的图元。
 * 来源里出现最多的值作为这一段的电压，一样多时有手工指定的值优先。与它不同的来源记为冲突（一样
 * 多时说不清谁错，段里每个来源都记）；手工指定的图元与它关联设备在库里的电压不同也记为冲突。
 * 每个图元自己的电压：手工 > 库里 > 所在段。
 * 一段里没有来源、也不接变压器的：取离它最近的、电压已知的变压器，段在变压器上方取高压侧，下方取
 * 低压侧。
 */
ARP_CANVAS_EXPORT VoltageReport inferVoltages(const CanvasSceneData &data, const EquipVoltageMap &equipKv);

/* 把识别结果写进「自动」图元的 voltageKv、lowVoltageKv；没识别出来的保持原值。返回改动的图元
 * 个数。组态工具每次修改画面后调用（SceneEditor::setAfterEdit），结果随画面保存，运行画面直接按
 * 它着色。 */
ARP_CANVAS_EXPORT int applyInferredVoltages(CanvasSceneData &data, const EquipVoltageMap &equipKv);

/* 变压器类图元（双绕组、三绕组、箱变、站用变、有载调压）：电压在这里分成高、低压两侧。 */
ARP_CANVAS_EXPORT bool isTransformerKind(qint64 graId);

}  // namespace canvas
}  // namespace arp

#endif
