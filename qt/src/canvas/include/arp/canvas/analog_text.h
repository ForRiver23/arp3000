#ifndef ARP_CANVAS_ANALOG_TEXT_H
#define ARP_CANVAS_ANALOG_TEXT_H

#include <QString>

namespace arp {
namespace canvas {

struct ShapeStyle;

/*
 * 数值量（遥测显示）的文字格式，组态工具「数值量」属性窗的「属性」一组，存在画面内容里（ShapeStyle）。
 * 显示格式按 NS3000 的写法：小数点前是整数位，小数点后每个 d 一位小数。
 *   d+     整数位不限（缺省）；
 *   ddd    整数位至少三位，不足补 0（待用户确认 NS3000 是补 0 还是补空格）；
 *   #      与 d 同义（旧画面里的 ##.## 照读）。
 * 格式为空时按两位小数（docs/ui/sld-runtime.md 第 5 节）。
 */
struct AnalogTextFormat {
    QString format;
    QString prefix;
    QString suffix;
    bool showPlus = false;
    bool showMinus = true;
    bool showValue = true;
};

AnalogTextFormat analogTextFormatOf(const ShapeStyle &style);
/* 格式里的小数位数。 */
int analogFormatDecimals(const QString &format);
/* 格式能不能解：只认 d、#、+ 和一个小数点。 */
bool analogFormatValid(const QString &format);
/* 前缀 + 符号 + 数值 + 后缀；不显示数值时只有前缀和后缀。 */
QString formatAnalogText(double value, const AnalogTextFormat &format);

}  // namespace canvas
}  // namespace arp

#endif
