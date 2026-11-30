#ifndef ARP_CANVAS_MEASURE_COLOR_H
#define ARP_CANVAS_MEASURE_COLOR_H

#include "arp/canvas/export.h"

#include <QColor>
#include <QString>

namespace arp {
namespace canvas {

// 量测的相别（docs/ui/sld-style.md 第 7 节）。
enum class MeasurePhase { None, A, B, C };

/* 从测点名认相别：只看最后一段（「PT110 Ua」「#1 光伏集电线 Ia」「35kV I 母 Uab」），去掉括号里的
 * 单位。Ua、Ia 是 A 相，线电压按头一个相（Uab A、Ubc B、Uca C）；中文写法「A相电压」「AB线电压」
 * 同理。认不出的（P、Q、COS、频率、温度……）是 None。 */
ARP_CANVAS_EXPORT MeasurePhase measurePhaseOf(const QString &pointName);

/* 量测文字的缺省颜色：相别色（A 黄、B 绿、C 红），其他量测白（SymbolColors）。 */
ARP_CANVAS_EXPORT QColor measureTextColor(const QString &pointName);

/* 颜色是不是自动给的（没设，或正好是相别色、量测白）：组态里换关联的测点时，只改自动给的颜色，
 * 用户在属性窗、格式栏里改过的保留。 */
ARP_CANVAS_EXPORT bool isAutoMeasureColor(const QColor &color);

}  // namespace canvas
}  // namespace arp

#endif
