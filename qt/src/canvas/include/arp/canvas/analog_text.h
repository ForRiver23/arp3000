#ifndef ARP_CANVAS_ANALOG_TEXT_H
#define ARP_CANVAS_ANALOG_TEXT_H

#include "arp/canvas/export.h"

#include <QString>
#include <QtGlobal>

namespace arp {
namespace canvas {

struct ShapeStyle;

/*
 * 数值量（遥测显示）的文字格式，组态工具「数值量」属性窗的「属性」一组，存在画面内容里（ShapeStyle）。
 * 显示格式写成 ##.###（用户 2026-11-17）：小数点后几个 # 就保留几位小数，整数部分的 # 只是占位，
 * 不补零，整数位多少就显示多少。缺省 ##.###，三位小数（docs/ui/sld-runtime.md 第 5 节）。
 * 旧写法照读：d 与 # 一样表示一位，但整数部分的 d 不足时补 0（ddd.d 显示 007.3）；d+ 整数位不限。
 * 显示格式写 BCD（不分大小写）时，遥测原值按 8421 BCD 码解：每 4 位二进制是一位十进制数（主变档位
 * 的 BCD 采集，0x17 即原值 23 显示 17）；原值不是非负整数或有一组大于 9 时写 Err（码错）。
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
/* 格式能不能解：只认 d、#、+ 和一个小数点，或者 BCD。 */
ARP_CANVAS_EXPORT bool analogFormatValid(const QString &format);
/* 显示格式是不是 BCD（8421 码）。 */
ARP_CANVAS_EXPORT bool analogFormatIsBcd(const QString &format);
/* 8421 BCD 解码：raw 是采集的原值（非负整数），每 4 位一位十进制数，低位在低 4 位。raw 不是非负
 * 整数、超出 15 位十进制或某一组大于 9 时返回假。 */
ARP_CANVAS_EXPORT bool decodeBcd8421(double raw, qint64 *value);
/* 写在画面上的码错（BCD 原值解不出）。 */
ARP_CANVAS_EXPORT QString bcdErrorText();
/* 前缀 + 符号 + 数值 + 后缀；不显示数值时只有前缀和后缀。 */
ARP_CANVAS_EXPORT QString formatAnalogText(double value, const AnalogTextFormat &format);

}  // namespace canvas
}  // namespace arp

#endif
