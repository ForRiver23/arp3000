#ifndef ARP_CANVAS_TABLE_PAINTER_H
#define ARP_CANVAS_TABLE_PAINTER_H

#include "arp/canvas/export.h"

#include "arp/canvas/table_style.h"

#include <QList>
#include <QString>

class QPainter;
class QRectF;

namespace arp {
namespace canvas {

struct AnalogTextFormat;

/* 遥信灯的状态（TableRowValue::lamp）。 */
enum TableLamp {
    TableLampNone = 0,          // 没数据：灰圈
    TableLampClosed = 1,        // 合：红
    TableLampOpen = 2,          // 分：绿
    TableLampInterrupted = 3,   // 数据不可信（断链、品质无效、过期）：白
    TableLampIndeterminate = 4  // 不定（双位遥信 00、11）：品红
};

/* 表格一行的显示值，与 TableStyle::rows 一一对应。 */
struct TableRowValue {
    // 遥测：按显示格式写好的值，没数据写 --，数据不可信写 ***（docs/ui/sld-runtime.md 第 5 节）。
    // 遥信：状态字（合、分、不定；没数据 --，不可信 ***）。
    QString text;
    int lamp = TableLampNone;
};

/*
 * 信号表格按图元的实际尺寸画（用户 2026-11-23）：表头一行，下面 rowCount 行等高；
 * 各列按宽度比例分宽。
 * 改图元尺寸只改格子大小，字号不变。遥测的实时值右对齐，信号灯是圆灯，合红分绿（sld-style 第 4 节的
 * 颜色规则）。onDark 为真时按黑底取缺省颜色。editing 为真时第一个空行写一行淡字提示拖入信号。
 */
ARP_CANVAS_EXPORT void paintSignalTable(QPainter *painter, const QRectF &rect, const TableStyle &style,
                      const QList<TableRowValue> &values, bool onDark, bool editing = false);

/* 编辑画面上的示意值：遥测按显示格式写一组数，遥信合、分交替。 */
ARP_CANVAS_EXPORT QList<TableRowValue> sampleTableValues(const TableStyle &style, const AnalogTextFormat &format);

/* 第 row 行（-1 是表头）第 column 列的格子；自检和命中用。 */
ARP_CANVAS_EXPORT QRectF tableCellRect(const QRectF &rect, const TableStyle &style, int row, int column);

/* 遥信值对应的灯和状态字：1 合、0 分，其余不定。 */
ARP_CANVAS_EXPORT int tableLampOf(double value);
ARP_CANVAS_EXPORT QString tableLampText(int lamp);

}  // namespace canvas
}  // namespace arp

#endif
