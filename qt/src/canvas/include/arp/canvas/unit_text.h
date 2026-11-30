#ifndef ARP_CANVAS_UNIT_TEXT_H
#define ARP_CANVAS_UNIT_TEXT_H

#include "arp/canvas/export.h"

#include <QString>

namespace arp {
namespace canvas {

/* 画在运行画面、表格、悬停卡上的单位文字：℃（U+2103）、℉（U+2109）换成 °C、°F（U+00B0 加字母）。
 * 量纲表（STDVALUNIT.VALUNITNAME）和画面里存的单位常写 ℃，有的 Linux 字体里没有这个字形，画出来
 * 是空白（2026-11-30 Debian 13 实机「主要运行遥测」的油温、绕温）；°C 在各平台的字体里都有。
 * 其他文字原样返回。 */
ARP_CANVAS_EXPORT QString displayUnitText(const QString &text);

} // namespace canvas
} // namespace arp

#endif
