#ifndef ARP_CANVAS_ANALOG_TEXT_H
#define ARP_CANVAS_ANALOG_TEXT_H

#include "arp/canvas/export.h"

#include <QString>

namespace arp {
namespace canvas {

struct ShapeStyle;

/*
 * 数值量（遥测显示）的文字格式，组态工具「数值量」属性窗的「属性」一组，存在画面内容里（ShapeStyle）。
 * 显示格式写成 ##.###（用户 2026-11-17）：小数点后几个 # 就保留几位小数，整数部分的 # 只是占位，
 * 不补零，整数位多少就显示多少。缺省 ##.###，三位小数（docs/ui/sld-runtime.md 第 5 节）。
 * 旧写法照读：d 与 # 一样表示一位，但整数部分的 d 不足时补 0（ddd.d 显示 007.3）；d+ 整数位不限。
 */
struct AnalogTextFormat {
    QString format;
    QString prefix;
    QString suffix;
    bool showPlus = false;
    bool showMinus = true;
    bool showValue = true;
};

ARP_CANVAS_EXPORT AnalogTextFormat analogTextFormatOf(const ShapeStyle &style);
/* 格式里的小数位数。 */
ARP_CANVAS_EXPORT int analogFormatDecimals(const QString &format);
/* 格式能不能解：只认 d、#、+ 和一个小数点。 */
ARP_CANVAS_EXPORT bool analogFormatValid(const QString &format);
/* 前缀 + 符号 + 数值 + 后缀；不显示数值时只有前缀和后缀。 */
ARP_CANVAS_EXPORT QString formatAnalogText(double value, const AnalogTextFormat &format);

}  // namespace canvas
}  // namespace arp

#endif
