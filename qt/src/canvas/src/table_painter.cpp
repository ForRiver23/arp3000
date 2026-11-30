#include "arp/canvas/table_painter.h"

#include "arp/canvas/analog_text.h"
#include "arp/canvas/unit_text.h"
#include "arp/ui/symbol_colors.h"

#include <QCoreApplication>
#include <QFont>
#include <QPainter>
#include <QPen>
#include <QRectF>

namespace arp {
namespace canvas {

namespace {

const int kDefaultFontPixels = 12;
// 格子里文字离左右边框的距离（场景单位）。
const qreal kCellPad = 6.0;

QString trTable(const char *text) {
    return QCoreApplication::translate("arp::canvas::TableStyle", text);
}

/* 表格配色：颜色没配时按底色取缺省。黑底（运行画面、组态黑底画布）深色表头、浅字；浅底浅灰表头。 */
struct TableColors {
    QColor body;
    QColor header;
    QColor headerText;
    QColor grid;
    QColor text;
    QColor hint;
};

TableColors tableColors(const TableStyle &style, bool onDark) {
    TableColors c;
    c.body = onDark ? QColor(0x12, 0x18, 0x20) : QColor(0xff, 0xff, 0xff);
    c.header = style.headerBackground.isValid()
                   ? style.headerBackground
                   : (onDark ? QColor(0x2a, 0x3a, 0x4c) : QColor(0xdf, 0xe5, 0xec));
    c.headerText = style.headerText.isValid()
                       ? style.headerText
                       : (onDark ? QColor(0xe8, 0xee, 0xf4) : QColor(0x1e, 0x2a, 0x36));
    c.grid = style.gridColor.isValid()
                 ? style.gridColor
                 : (onDark ? QColor(0x4a, 0x58, 0x68) : QColor(0xaa, 0xb4, 0xc0));
    // 名称与数值用白字（sld-style 第 5 节「其他量测」），浅底用深墨。
    c.text = style.textColor.isValid()
                 ? style.textColor
                 : (onDark ? QColor(0xff, 0xff, 0xff) : QColor(0x20, 0x20, 0x20));
    c.hint = onDark ? QColor(0x80, 0x8c, 0x98) : QColor(0x98, 0xa0, 0xa8);
    return c;
}

int totalRatio(const TableStyle &style) {
    int total = 0;
    for (int i = 0; i < style.columns.size(); ++i) {
        total += qMax(1, style.columns.at(i).widthRatio);
    }
    return qMax(1, total);
}

Qt::Alignment cellAlign(TableColumnRole role) {
    switch (role) {
        case TableColumnRole::Description:
            return Qt::AlignLeft | Qt::AlignVCenter;
        case TableColumnRole::Value:
            return Qt::AlignRight | Qt::AlignVCenter;
        default:
            break;
    }
    return Qt::AlignCenter;
}

void drawLamp(QPainter *painter, const QRectF &cell, int lamp, const TableColors &c) {
    const qreal d = qMax<qreal>(4.0, qMin(cell.height() * 0.62, cell.width() * 0.6));
    const QRectF circle(cell.center().x() - d / 2.0, cell.center().y() - d / 2.0, d, d);
    QColor fill;
    switch (lamp) {
        case TableLampClosed:
            fill = arp::ui::SymbolColors::closed();
            break;
        case TableLampOpen:
            fill = arp::ui::SymbolColors::open();
            break;
        case TableLampInterrupted:
            fill = arp::ui::SymbolColors::interruptedBlock();
            break;
        case TableLampIndeterminate:
            fill = arp::ui::SymbolColors::indeterminate();
            break;
        default:
            break;
    }
    if (!fill.isValid()) {
        // 没数据：只画一个灰圈，不填色，与合、分一眼区分开。
        painter->setPen(QPen(c.hint, qMax<qreal>(1.0, d * 0.1)));
        painter->setBrush(Qt::NoBrush);
        painter->drawEllipse(circle.adjusted(d * 0.05, d * 0.05, -d * 0.05, -d * 0.05));
        return;
    }
    painter->setPen(QPen(fill.darker(160), qMax<qreal>(1.0, d * 0.08)));
    painter->setBrush(fill);
    painter->drawEllipse(circle);
    // 上沿一点高光，像一盏灯而不是一个色块。
    painter->setPen(Qt::NoPen);
    QColor gloss(255, 255, 255, 90);
    painter->setBrush(gloss);
    painter->drawEllipse(
        QRectF(circle.left() + d * 0.24, circle.top() + d * 0.14, d * 0.34, d * 0.24));
}

QString cellText(const TableStyle &style, int row, TableColumnRole role,
                 const QList<TableRowValue> &values) {
    if (role == TableColumnRole::Index) {
        return QString::number(row + 1);
    }
    if (row >= style.rows.size()) {
        return QString();
    }
    const TableRow &bound = style.rows.at(row);
    const TableRowValue value = row < values.size() ? values.at(row) : TableRowValue();
    switch (role) {
        case TableColumnRole::Description:
            return bound.name.isEmpty() ? QString::number(bound.signalId) : bound.name;
        case TableColumnRole::Value: {
            const QString text = value.text.isEmpty() ? QStringLiteral("--") : value.text;
            // 没放单位列时单位跟在值后面；没数据、不可信时不写单位。
            const bool numeric = text != QLatin1String("--") && text != QLatin1String("***");
            if (numeric && !bound.unit.isEmpty() && !tableHasColumn(style, TableColumnRole::Unit)) {
                return text + QLatin1Char(' ') + displayUnitText(bound.unit);
            }
            return text;
        }
        case TableColumnRole::Unit:
            return displayUnitText(bound.unit);
        case TableColumnRole::State:
            return value.text.isEmpty() ? QStringLiteral("--") : value.text;
        default:
            break;
    }
    return QString();
}

}  // namespace

QRectF tableCellRect(const QRectF &rect, const TableStyle &style, int row, int column) {
    const int lines = qMax(1, style.rowCount) + 1;
    const qreal rowH = rect.height() / lines;
    const int total = totalRatio(style);
    qreal left = rect.left();
    qreal width = rect.width();
    int before = 0;
    for (int i = 0; i < style.columns.size(); ++i) {
        const int ratio = qMax(1, style.columns.at(i).widthRatio);
        if (i == column) {
            left = rect.left() + rect.width() * before / total;
            width = rect.width() * ratio / total;
            break;
        }
        before += ratio;
    }
    return QRectF(left, rect.top() + rowH * (row + 1), width, rowH);
}

int tableLampOf(double value) {
    const int v = qRound(value);
    if (v == 1) {
        return TableLampClosed;
    }
    if (v == 0) {
        return TableLampOpen;
    }
    return TableLampIndeterminate;
}

QString tableLampText(int lamp) {
    switch (lamp) {
        case TableLampClosed:
            return trTable("合");
        case TableLampOpen:
            return trTable("分");
        case TableLampIndeterminate:
            return trTable("不定");
        case TableLampInterrupted:
            return QStringLiteral("***");
        default:
            break;
    }
    return QStringLiteral("--");
}

QList<TableRowValue> sampleTableValues(const TableStyle &style, const AnalogTextFormat &format) {
    QList<TableRowValue> values;
    for (int i = 0; i < style.rows.size(); ++i) {
        TableRowValue value;
        if (style.type == SignalTableType::Telemetry) {
            value.text = formatAnalogText(10.0 + i * 12.345, format);
        } else {
            value.lamp = i % 2 == 0 ? TableLampClosed : TableLampOpen;
            value.text = tableLampText(value.lamp);
        }
        values.append(value);
    }
    return values;
}

void paintSignalTable(QPainter *painter, const QRectF &rect, const TableStyle &style,
                      const QList<TableRowValue> &values, bool onDark, bool editing) {
    if (painter == nullptr || rect.width() < 4.0 || rect.height() < 4.0 ||
        style.columns.isEmpty()) {
        return;
    }
    const TableColors c = tableColors(style, onDark);
    const int rows = qMax(1, style.rowCount);
    const qreal rowH = rect.height() / (rows + 1);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setRenderHint(QPainter::TextAntialiasing, true);
    painter->setPen(Qt::NoPen);
    painter->setBrush(c.body);
    painter->drawRect(rect);
    painter->setBrush(c.header);
    painter->drawRect(QRectF(rect.left(), rect.top(), rect.width(), rowH));

    // 字号不随图元尺寸变；行太矮时收到放得下为止，免得压到下一行。
    QFont font = painter->font();
    const int wanted = style.fontPixelSize > 0 ? style.fontPixelSize : kDefaultFontPixels;
    font.setPixelSize(qMax(6, qMin(wanted, static_cast<int>(rowH - 4.0))));
    font.setBold(true);
    painter->setFont(font);
    painter->setPen(c.headerText);
    for (int col = 0; col < style.columns.size(); ++col) {
        const TableColumn &column = style.columns.at(col);
        const QRectF cell = tableCellRect(rect, style, -1, col);
        const QString title = column.title.isEmpty() ? tableColumnTitle(column.role) : column.title;
        painter->drawText(cell.adjusted(kCellPad, 0.0, -kCellPad, 0.0),
                          Qt::AlignCenter | Qt::TextSingleLine, title);
    }

    font.setBold(false);
    painter->setFont(font);
    for (int row = 0; row < rows; ++row) {
        for (int col = 0; col < style.columns.size(); ++col) {
            const TableColumnRole role = style.columns.at(col).role;
            const QRectF cell = tableCellRect(rect, style, row, col);
            if (role == TableColumnRole::Lamp) {
                if (row < style.rows.size()) {
                    const int lamp = row < values.size() ? values.at(row).lamp : TableLampNone;
                    drawLamp(painter, cell, lamp, c);
                }
                continue;
            }
            const QString text = cellText(style, row, role, values);
            if (text.isEmpty()) {
                continue;
            }
            painter->setPen(role == TableColumnRole::Index ? c.hint : c.text);
            painter->drawText(cell.adjusted(kCellPad, 0.0, -kCellPad, 0.0),
                              cellAlign(role) | Qt::TextSingleLine, text);
        }
    }
    if (editing && style.rows.size() < rows) {
        // 编辑时在第一个空行写提示：信号从信号页拖进来，按拖的次序往下排。写在信号点描述那一格里
        // （没有这一列时写在第一格），不压网格线。
        int hintColumn = 0;
        for (int col = 0; col < style.columns.size(); ++col) {
            if (style.columns.at(col).role == TableColumnRole::Description) {
                hintColumn = col;
                break;
            }
        }
        const QRectF cell = tableCellRect(rect, style, style.rows.size(), hintColumn);
        painter->setPen(c.hint);
        painter->drawText(cell.adjusted(kCellPad, 0.0, -kCellPad, 0.0),
                          Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine,
                          style.type == SignalTableType::Telemetry ? trTable("拖入遥测信号")
                                                                   : trTable("拖入遥信信号"));
    }

    // 网格：表头下沿一道粗一点的线，其余细线；外框最后画，压在格子上面。
    painter->setRenderHint(QPainter::Antialiasing, false);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(c.grid, 1.0));
    for (int row = 2; row <= rows; ++row) {
        const qreal y = rect.top() + rowH * row;
        painter->drawLine(QPointF(rect.left(), y), QPointF(rect.right(), y));
    }
    for (int col = 1; col < style.columns.size(); ++col) {
        const qreal x = tableCellRect(rect, style, -1, col).left();
        painter->drawLine(QPointF(x, rect.top()), QPointF(x, rect.bottom()));
    }
    painter->setPen(QPen(c.grid, 2.0));
    const qreal headerBottom = rect.top() + rowH;
    painter->drawLine(QPointF(rect.left(), headerBottom), QPointF(rect.right(), headerBottom));
    painter->drawRect(rect.adjusted(0.5, 0.5, -0.5, -0.5));
    painter->restore();
}

}  // namespace canvas
}  // namespace arp
