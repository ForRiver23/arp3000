#include "arp/canvas/table_style.h"

#include "arp/canvas/scene_data.h"

#include <QCoreApplication>
#include <QDataStream>

namespace arp {
namespace canvas {

namespace {

// 信号表格的 GRAID（symbol_kind.h 的 SymbolKindTelemetryTable、SymbolKindDigitalTable，与它同值）。
const qint64 kTelemetryTableGraId = 6004;
const qint64 kDigitalTableGraId = 6005;
// 画面内容里一张表格最多读这么多列、行：损坏的个数不按它循环（界面上限是 8 列、64 行）。
const qint32 kMaxStoredItems = 4096;

QString trTable(const char *text) {
    return QCoreApplication::translate("arp::canvas::TableStyle", text);
}

TableColumn makeColumn(TableColumnRole role, int ratio) {
    TableColumn column;
    column.role = role;
    column.widthRatio = ratio;
    return column;
}

}  // namespace

bool isSignalTable(qint64 graId) {
    return graId == kTelemetryTableGraId || graId == kDigitalTableGraId;
}

SignalTableType tableTypeOf(qint64 graId) {
    return graId == kDigitalTableGraId ? SignalTableType::Digital : SignalTableType::Telemetry;
}

QList<TableColumnRole> tableColumnRoles(SignalTableType type) {
    QList<TableColumnRole> roles;
    roles << TableColumnRole::Index << TableColumnRole::Description;
    if (type == SignalTableType::Telemetry) {
        roles << TableColumnRole::Value << TableColumnRole::Unit;
    } else {
        roles << TableColumnRole::Lamp << TableColumnRole::State;
    }
    return roles;
}

QString tableColumnTitle(TableColumnRole role) {
    switch (role) {
        case TableColumnRole::Description:
            return trTable("信号点描述");
        case TableColumnRole::Value:
            return trTable("实时值");
        case TableColumnRole::Unit:
            return trTable("单位");
        case TableColumnRole::Lamp:
            return trTable("信号灯");
        case TableColumnRole::State:
            return trTable("状态");
        case TableColumnRole::Index:
            return trTable("序号");
    }
    return QString();
}

QList<TableColumn> defaultTableColumns(SignalTableType type) {
    QList<TableColumn> columns;
    if (type == SignalTableType::Telemetry) {
        columns << makeColumn(TableColumnRole::Description, 5)
                << makeColumn(TableColumnRole::Value, 3) << makeColumn(TableColumnRole::Unit, 2);
    } else {
        columns << makeColumn(TableColumnRole::Description, 7)
                << makeColumn(TableColumnRole::Lamp, 3);
    }
    return columns;
}

TableStyle defaultTableStyle(qint64 graId) {
    TableStyle style;
    style.type = tableTypeOf(graId);
    style.columns = defaultTableColumns(style.type);
    return style;
}

TableStyle tableStyleOf(const Element &element) {
    TableStyle style;
    if (!element.table.columns.isEmpty()) {
        style = element.table;
    } else if (element.table != TableStyle()) {
        // 列都去掉了、但行数、颜色、字号或各行信号配过的空表格：照配的画，列取缺省。
        style = element.table;
        style.columns = defaultTableColumns(tableTypeOf(element.graId));
    } else {
        style = defaultTableStyle(element.graId);
    }
    style.type = tableTypeOf(element.graId);
    return style;
}

void resizeTableRows(TableStyle *style, int rowCount) {
    if (style == nullptr) {
        return;
    }
    style->rowCount = qBound(kTableMinRows, rowCount, kTableMaxRows);
    while (style->rows.size() > style->rowCount) {
        style->rows.removeLast();
    }
}

bool tableHasColumn(const TableStyle &style, TableColumnRole role) {
    for (int i = 0; i < style.columns.size(); ++i) {
        if (style.columns.at(i).role == role) {
            return true;
        }
    }
    return false;
}

PointTableKind tablePointKind(SignalTableType type) {
    return type == SignalTableType::Digital ? PointTableKind::RtDigital : PointTableKind::RtAnalog;
}

TableDropResult appendTableSignal(TableStyle *style, PointTableKind kind, qint64 signalId,
                                  const QString &name, const QString &unit) {
    if (style == nullptr || signalId <= 0 || kind != tablePointKind(style->type)) {
        return TableDropResult::WrongKind;
    }
    for (int i = 0; i < style->rows.size(); ++i) {
        if (style->rows.at(i).signalId == signalId) {
            return TableDropResult::Duplicate;
        }
    }
    // 行满了拒绝而不是自动加行：图元的高度是按行数摆好的，自动加行会挤占画面上别的图元。
    if (style->rows.size() >= style->rowCount) {
        return TableDropResult::Full;
    }
    TableRow row;
    row.signalId = signalId;
    row.name = name;
    row.unit = style->type == SignalTableType::Telemetry ? unit : QString();
    style->rows.append(row);
    return TableDropResult::Added;
}

void fillTableBlanks(TableStyle *style, const QHash<qint64, QString> &names,
                     const QHash<qint64, QString> &units) {
    if (style == nullptr) {
        return;
    }
    const bool telemetry = style->type == SignalTableType::Telemetry;
    for (int i = 0; i < style->rows.size(); ++i) {
        TableRow &row = style->rows[i];
        if (row.name.trimmed().isEmpty()) {
            row.name = names.value(row.signalId).trimmed();
        }
        if (telemetry && row.unit.trimmed().isEmpty()) {
            row.unit = units.value(row.signalId).trimmed();
        }
    }
}

QString tableDropMessage(TableDropResult result, SignalTableType type) {
    switch (result) {
        case TableDropResult::Added:
            return QString();
        case TableDropResult::WrongKind:
            return type == SignalTableType::Telemetry ? trTable("遥测表格只接遥测")
                                                      : trTable("遥信表格只接遥信");
        case TableDropResult::Duplicate:
            return trTable("这个信号已经在表格里");
        case TableDropResult::Full:
            return trTable("表格的行已经排满，请在属性里加大行数");
    }
    return QString();
}

void writeTableStyle(QDataStream &stream, const TableStyle &style) {
    stream << static_cast<qint32>(style.type) << static_cast<qint32>(style.rowCount)
           << style.headerBackground << style.headerText << style.gridColor << style.textColor
           << static_cast<qint32>(style.fontPixelSize);
    stream << static_cast<qint32>(style.columns.size());
    for (int i = 0; i < style.columns.size(); ++i) {
        const TableColumn &c = style.columns.at(i);
        stream << static_cast<qint32>(c.role) << c.title << static_cast<qint32>(c.widthRatio);
    }
    stream << static_cast<qint32>(style.rows.size());
    for (int i = 0; i < style.rows.size(); ++i) {
        const TableRow &r = style.rows.at(i);
        stream << r.signalId << r.name << r.unit;
    }
}

void readTableStyle(QDataStream &stream, TableStyle *style) {
    qint32 type = 0;
    qint32 rowCount = 0;
    qint32 font = 0;
    stream >> type >> rowCount >> style->headerBackground >> style->headerText >>
        style->gridColor >> style->textColor >> font;
    style->type = type == 1 ? SignalTableType::Digital : SignalTableType::Telemetry;
    style->rowCount = qBound(kTableMinRows, static_cast<int>(rowCount), kTableMaxRows);
    style->fontPixelSize = font;
    qint32 count = 0;
    stream >> count;
    style->columns.clear();
    if (count < 0 || count > kMaxStoredItems) {
        stream.setStatus(QDataStream::ReadCorruptData);
        return;
    }
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; ++i) {
        TableColumn c;
        qint32 role = 0;
        qint32 ratio = 1;
        stream >> role >> c.title >> ratio;
        c.role = static_cast<TableColumnRole>(qBound(0, static_cast<int>(role), 5));
        c.widthRatio = qMax(1, static_cast<int>(ratio));
        style->columns.append(c);
    }
    stream >> count;
    style->rows.clear();
    if (count < 0 || count > kMaxStoredItems) {
        stream.setStatus(QDataStream::ReadCorruptData);
        return;
    }
    for (qint32 i = 0; i < count && stream.status() == QDataStream::Ok; ++i) {
        TableRow r;
        stream >> r.signalId >> r.name >> r.unit;
        style->rows.append(r);
    }
}

bool operator==(const TableColumn &a, const TableColumn &b) {
    return a.role == b.role && a.title == b.title && a.widthRatio == b.widthRatio;
}

bool operator==(const TableRow &a, const TableRow &b) {
    return a.signalId == b.signalId && a.name == b.name && a.unit == b.unit;
}

bool operator==(const TableStyle &a, const TableStyle &b) {
    return a.type == b.type && a.rowCount == b.rowCount && a.columns == b.columns &&
           a.rows == b.rows && a.headerBackground == b.headerBackground &&
           a.headerText == b.headerText && a.gridColor == b.gridColor &&
           a.textColor == b.textColor && a.fontPixelSize == b.fontPixelSize;
}

}  // namespace canvas
}  // namespace arp
