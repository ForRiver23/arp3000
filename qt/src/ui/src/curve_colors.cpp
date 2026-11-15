#include "arp/ui/curve_colors.h"

namespace arp {
namespace ui {
namespace {

// 蓝、焦橙、紫、青、玫红、棕、靛、石板灰。
const QRgb kCurveColors[] = {0x1F5FBF, 0xC2410C, 0x7E3FA6, 0x00838F,
                             0xAD1457, 0x6D4C41, 0x3949AB, 0x455A64};
const int kCurveColorCount = static_cast<int>(sizeof(kCurveColors) / sizeof(kCurveColors[0]));

}  // namespace

int CurveColors::count() { return kCurveColorCount; }

QColor CurveColors::color(int index) {
    const int at = ((index % kCurveColorCount) + kCurveColorCount) % kCurveColorCount;
    return QColor(kCurveColors[at]);
}

}  // namespace ui
}  // namespace arp
