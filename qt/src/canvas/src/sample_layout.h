#ifndef ARP_CANVAS_SAMPLE_LAYOUT_H
#define ARP_CANVAS_SAMPLE_LAYOUT_H

#include "arp/canvas/canvas_scene_data.h"

#include <QString>

#include <functional>

namespace arp {
namespace canvas {

// 合成样例站（测试光伏电站）的版面与显示属性：坐标、电压等级、手车、母线长度，
// 以及接母线的连线所用的分接。版面按 docs/ui/sld-style.md 第 9 节，由 Opus 维护。
// idOf 把样例键（设备号或框架名，如 "844"、"BUS35"）换成图元 ID；找不到的键跳过。
void applySampleLayout(CanvasSceneData *data, const std::function<QString(const QString &)> &idOf);
// 母线下方第 tap 个间隔（0～7）的中线 x，量测显示对齐它。
qreal sampleBayCenterX(int tap);

} // namespace canvas
} // namespace arp

#endif
