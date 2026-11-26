#ifndef ARP_CANVAS_TABLE_STYLE_H
#define ARP_CANVAS_TABLE_STYLE_H

#include "arp/canvas/export.h"

#include "arp/canvas/signal_point_records.h"

#include <QColor>
#include <QHash>
#include <QList>
#include <QString>
#include <QtGlobal>

class QDataStream;

namespace arp {
namespace canvas {

struct CanvasElement;

/*
 * 信号表格元件的配置（用户 2026-11-23「设置一个表格元件用于遥测 遥信显示 常见遥测列为 信号点描述
 * 实时值 单位 遥信列为 信号点描述 信号灯 由用户定义列与行数量 按拖动到表格上顺序显示」）。
 * 存在画面内容里（格式版本 22），不新造数据库列。表格类型跟着 GRAID：6004 遥测表格、6005 遥信表格
 * （symbol_kind.h 的 SymbolKindTelemetryTable、SymbolKindDigitalTable）。
 */

/* 表格类型：遥测表格的行关联遥测（RTANALOG.YCSIGNALID），
 * 遥信表格的行关联遥信（RTDIGITAL.YXSIGNALID）。 */
enum class SignalTableType { Telemetry = 0, Digital = 1 };

/* 一列显示什么。按整数存进画面内容，值不要改。 */
enum class TableColumnRole {
    Description = 0,  // 信号点描述
    Value = 1,        // 实时值（遥测）
    Unit = 2,         // 单位（遥测）
    Lamp = 3,         // 信号灯（遥信）：合红分绿
    State = 4,        // 状态文字（遥信）：合、分
    Index = 5         // 序号
};

struct TableColumn {
    TableColumnRole role = TableColumnRole::Description;
    // 表头文字；空串时写这一列的缺省名称（tableColumnTitle）。
    QString title;
    // 宽度比例：各列按比例分图元宽度。
    int widthRatio = 1;
};

/* 一行关联的信号：拖到表格上时按拖的次序排在后面。name 是信号描述，unit 只给遥测，拖上来时
 * 都从点表带出（用户 2026-11-23「信号描述与单位都应该从拖动数据关联时自动填入」），可以改；
 * 留空时画面按点表当前的描述、单位显示（fillTableBlanks）。 */
struct TableRow {
    qint64 signalId = 0;
    QString name;
    QString unit;
};

struct TableStyle {
    SignalTableType type = SignalTableType::Telemetry;
    // 行数（不含表头），用户定；rows 不会多于它。
    int rowCount = 8;
    QList<TableColumn> columns;
    QList<TableRow> rows;
    // 颜色无效时按画布的底色取缺省（黑底深灰表头、浅底浅灰表头）。
    QColor headerBackground;
    QColor headerText;
    QColor gridColor;
    QColor textColor;
    // 字号（像素）；0 取缺省 12。表头与内容同一个字号，改图元尺寸不缩放字。
    int fontPixelSize = 0;
};

/* 行数、列数的上下限。 */
const int kTableMinRows = 1;
const int kTableMaxRows = 64;
const int kTableMaxColumns = 8;
/* 缺省的表头、每行高度（场景单位），图元库尺寸按它定：360 × 24 ×（8 + 1）。 */
const int kTableDefaultRowHeight = 24;

ARP_CANVAS_EXPORT bool isSignalTable(qint64 graId);
/* 表格元件的类型：按 GRAID；不是表格元件时按遥测。 */
ARP_CANVAS_EXPORT SignalTableType tableTypeOf(qint64 graId);
/* 某类表格能放哪些列，次序就是列选择里的次序。 */
ARP_CANVAS_EXPORT QList<TableColumnRole> tableColumnRoles(SignalTableType type);
/* 列的缺省表头（信号点描述、实时值、单位、信号灯、状态、序号）。 */
ARP_CANVAS_EXPORT QString tableColumnTitle(TableColumnRole role);
/* 遥测表格缺省三列（信号点描述 / 实时值 / 单位），遥信表格缺省两列（信号点描述 / 信号灯）。 */
ARP_CANVAS_EXPORT QList<TableColumn> defaultTableColumns(SignalTableType type);
ARP_CANVAS_EXPORT TableStyle defaultTableStyle(qint64 graId);
/* 画图用的配置：配过的照用，没配过的按 GRAID 取缺省；类型总是跟 GRAID。 */
ARP_CANVAS_EXPORT TableStyle tableStyleOf(const CanvasElement &element);
/* 行数改了：限在上下限之间，多出来的已关联行从后面去掉。 */
ARP_CANVAS_EXPORT void resizeTableRows(TableStyle *style, int rowCount);
/* 列里有没有某种角色。 */
ARP_CANVAS_EXPORT bool tableHasColumn(const TableStyle &style, TableColumnRole role);
/* 某类表格接哪种点：遥测表格接遥测，遥信表格接遥信。 */
ARP_CANVAS_EXPORT PointTableKind tablePointKind(SignalTableType type);

/* 拖一个信号到表格上的结果。行满了拒绝，不自动加行（用户可在属性窗里加行数）。 */
enum class TableDropResult { Added, WrongKind, Duplicate, Full };
/* 把信号排到下一个空行（按拖的次序）。点的种类不对、已在表里、行满了时不改，返回原因。 */
ARP_CANVAS_EXPORT TableDropResult appendTableSignal(TableStyle *style, PointTableKind kind, qint64 signalId,
                                  const QString &name, const QString &unit);
/* 描述或单位留空的行按点表补上（老画面、拖入时点表还没有描述或量纲的行）：names 按信号号给
 * 描述（遥测表格给遥测的，遥信表格给遥信的），units 按遥测号给单位，只补遥测表格。
 * 已填的不动；点表里也没有的仍空着。 */
ARP_CANVAS_EXPORT void fillTableBlanks(TableStyle *style, const QHash<qint64, QString> &names,
                     const QHash<qint64, QString> &units);
/* 拒绝时状态栏里的话。 */
ARP_CANVAS_EXPORT QString tableDropMessage(TableDropResult result, SignalTableType type);

ARP_CANVAS_EXPORT void writeTableStyle(QDataStream &stream, const TableStyle &style);
ARP_CANVAS_EXPORT void readTableStyle(QDataStream &stream, TableStyle *style);

ARP_CANVAS_EXPORT bool operator==(const TableColumn &a, const TableColumn &b);
ARP_CANVAS_EXPORT bool operator==(const TableRow &a, const TableRow &b);
ARP_CANVAS_EXPORT bool operator==(const TableStyle &a, const TableStyle &b);
inline bool operator!=(const TableStyle &a, const TableStyle &b) { return !(a == b); }

}  // namespace canvas
}  // namespace arp

#endif
