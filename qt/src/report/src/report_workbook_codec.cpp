#include "report_workbook_codec.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>

namespace arp {
namespace report {

namespace {

const char kWorkbookFormat[] = "arp3000.report.sheet";
const int kWorkbookVersion = 1;

QJsonObject encodeIntMap(const QHash<int, int> &map)
{
    QJsonObject obj;
    for (QHash<int, int>::const_iterator it = map.constBegin(); it != map.constEnd(); ++it) {
        if (it.value() > 0) {
            obj.insert(QString::number(it.key()), it.value());
        }
    }
    return obj;
}

void decodeIntMap(const QJsonObject &obj, QHash<int, int> *out)
{
    out->clear();
    for (QJsonObject::const_iterator it = obj.constBegin(); it != obj.constEnd(); ++it) {
        bool ok = false;
        const int key = it.key().toInt(&ok);
        const int value = it.value().toInt(0);
        if (ok && key >= 0 && value > 0) {
            out->insert(key, value);
        }
    }
}

QJsonObject encodeCell(const ReportCell &cell)
{
    QJsonObject obj;
    obj.insert(QStringLiteral("r"), cell.row);
    obj.insert(QStringLiteral("c"), cell.col);
    obj.insert(QStringLiteral("t"), cell.cellType);
    if (cell.cellType == kCellTypeFormula) {
        obj.insert(QStringLiteral("f"), cell.formula);
        obj.insert(QStringLiteral("d"), cell.decimalPlaces);
    } else if (cell.cellType == kCellTypeText || cell.cellType == kCellTypeStaticNumber) {
        if (!cell.text.isEmpty()) {
            obj.insert(QStringLiteral("v"), cell.text);
        }
        if (cell.cellType == kCellTypeStaticNumber) {
            obj.insert(QStringLiteral("d"), cell.decimalPlaces);
        }
    }
    if (cell.bold) obj.insert(QStringLiteral("b"), true);
    if (cell.italic) obj.insert(QStringLiteral("i"), true);
    if (cell.underline) obj.insert(QStringLiteral("u"), true);
    if (cell.hAlign != 0) obj.insert(QStringLiteral("ha"), cell.hAlign);
    if (cell.vAlign != 0) obj.insert(QStringLiteral("va"), cell.vAlign);
    if (cell.fontSize > 0) obj.insert(QStringLiteral("fs"), cell.fontSize);
    return obj;
}

void decodeCell(const QJsonObject &obj, ReportDocument *document)
{
    const int row = obj.value(QStringLiteral("r")).toInt(-1);
    const int col = obj.value(QStringLiteral("c")).toInt(-1);
    if (!document->contains(row, col)) {
        return;
    }
    ReportCell &cell = document->cellAt(row, col);
    const int type = obj.value(QStringLiteral("t")).toInt(kCellTypeText);
    if (type == kCellTypeFormula) {
        cell.cellType = kCellTypeFormula;
        cell.formula = obj.value(QStringLiteral("f")).toString();
        if (obj.contains(QStringLiteral("d"))) {
            cell.decimalPlaces = obj.value(QStringLiteral("d")).toInt(1);
        }
    } else if (type == kCellTypeText || type == kCellTypeStaticNumber) {
        cell.cellType = type;
        cell.text = obj.value(QStringLiteral("v")).toString();
        if (type == kCellTypeStaticNumber && obj.contains(QStringLiteral("d"))) {
            cell.decimalPlaces = obj.value(QStringLiteral("d")).toInt(1);
        }
    }
    cell.bold = obj.value(QStringLiteral("b")).toBool(false);
    cell.italic = obj.value(QStringLiteral("i")).toBool(false);
    cell.underline = obj.value(QStringLiteral("u")).toBool(false);
    cell.hAlign = obj.value(QStringLiteral("ha")).toInt(0);
    cell.vAlign = obj.value(QStringLiteral("va")).toInt(0);
    cell.fontSize = obj.value(QStringLiteral("fs")).toInt(0);
}

} // namespace

QByteArray encodeReportWorkbook(const ReportDocument &document, bool withTimeCells)
{
    QJsonObject root;
    root.insert(QStringLiteral("format"), QLatin1String(kWorkbookFormat));
    root.insert(QStringLiteral("version"), kWorkbookVersion);
    root.insert(QStringLiteral("rows"), document.rowCount());
    root.insert(QStringLiteral("cols"), document.colCount());
    root.insert(QStringLiteral("maxMinMode"), document.maxMinMode());
    root.insert(QStringLiteral("minutesOffset"), document.minutesOffset());
    root.insert(QStringLiteral("timeAxis"), document.timeAxisOrientation());
    const QPoint queryCell = document.queryRangeCell();
    if (queryCell.x() >= 0 && queryCell.y() >= 0) {
        root.insert(QStringLiteral("queryRow"), queryCell.y());
        root.insert(QStringLiteral("queryCol"), queryCell.x());
    }

    QJsonArray merges;
    const QVector<CellSpan> &spans = document.mergedRanges();
    for (int i = 0; i < spans.size(); ++i) {
        const CellSpan &s = spans.at(i);
        QJsonArray item;
        item.append(s.row);
        item.append(s.col);
        item.append(s.rowSpan);
        item.append(s.colSpan);
        merges.append(item);
    }
    if (!merges.isEmpty()) {
        root.insert(QStringLiteral("merges"), merges);
    }
    if (!document.columnWidths().isEmpty()) {
        root.insert(QStringLiteral("colWidths"), encodeIntMap(document.columnWidths()));
    }
    if (!document.rowHeights().isEmpty()) {
        root.insert(QStringLiteral("rowHeights"), encodeIntMap(document.rowHeights()));
    }

    QJsonArray cells;
    QJsonArray times;
    for (int row = 0; row < document.rowCount(); ++row) {
        for (int col = 0; col < document.colCount(); ++col) {
            const ReportCell &cell = document.cellAt(row, col);
            if (withTimeCells && cell.cellType == kCellTypeTimeLabel) {
                times.append(QJsonArray() << row << col << double(cell.offsetTime));
            }
            const bool hasContent = cell.cellType == kCellTypeFormula
                                    || ((cell.cellType == kCellTypeText || cell.cellType == kCellTypeStaticNumber)
                                        && !cell.text.isEmpty());
            if (!hasContent && !cell.hasStyle()) {
                continue;
            }
            cells.append(encodeCell(cell));
        }
    }
    if (!cells.isEmpty()) {
        root.insert(QStringLiteral("cells"), cells);
    }
    if (!times.isEmpty()) {
        root.insert(QStringLiteral("times"), times);
    }
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool decodeReportWorkbook(const QByteArray &bytes, ReportDocument *document)
{
    if (document == nullptr || bytes.isEmpty()) {
        return false;
    }
    QJsonParseError err;
    const QJsonDocument parsed = QJsonDocument::fromJson(bytes, &err);
    if (err.error != QJsonParseError::NoError || !parsed.isObject()) {
        return false;
    }
    const QJsonObject root = parsed.object();
    if (root.value(QStringLiteral("format")).toString() != QLatin1String(kWorkbookFormat)) {
        return false;
    }
    const int rows = qMax(document->rowCount(), root.value(QStringLiteral("rows")).toInt(0));
    const int cols = qMax(document->colCount(), root.value(QStringLiteral("cols")).toInt(0));
    if (rows > document->rowCount() || cols > document->colCount()) {
        document->resize(rows, cols);
    }
    document->setMaxMinMode(root.value(QStringLiteral("maxMinMode")).toInt(kStatModeFullSamples));
    document->setMinutesOffset(root.value(QStringLiteral("minutesOffset")).toInt(0));
    if (root.contains(QStringLiteral("timeAxis"))) {
        document->setTimeAxisOrientation(root.value(QStringLiteral("timeAxis")).toInt());
    }
    if (root.contains(QStringLiteral("queryRow")) && root.contains(QStringLiteral("queryCol"))) {
        document->setQueryRangeCell(root.value(QStringLiteral("queryRow")).toInt(-1),
                                    root.value(QStringLiteral("queryCol")).toInt(-1));
    }
    decodeIntMap(root.value(QStringLiteral("colWidths")).toObject(), &document->columnWidths());
    decodeIntMap(root.value(QStringLiteral("rowHeights")).toObject(), &document->rowHeights());

    const QJsonArray cells = root.value(QStringLiteral("cells")).toArray();
    for (int i = 0; i < cells.size(); ++i) {
        if (cells.at(i).isObject()) {
            decodeCell(cells.at(i).toObject(), document);
        }
    }
    const QJsonArray times = root.value(QStringLiteral("times")).toArray();
    for (int i = 0; i < times.size(); ++i) {
        const QJsonArray item = times.at(i).toArray();
        const int row = item.at(0).toInt(-1);
        const int col = item.at(1).toInt(-1);
        if (item.size() == 3 && document->contains(row, col)) {
            ReportCell &cell = document->cellAt(row, col);
            cell.cellType = kCellTypeTimeLabel;
            cell.offsetTime = static_cast<qint64>(item.at(2).toDouble());
        }
    }
    QVector<CellSpan> merges;
    const QJsonArray mergeArray = root.value(QStringLiteral("merges")).toArray();
    for (int i = 0; i < mergeArray.size(); ++i) {
        const QJsonArray item = mergeArray.at(i).toArray();
        if (item.size() == 4) {
            merges.append(CellSpan(item.at(0).toInt(), item.at(1).toInt(),
                                   item.at(2).toInt(), item.at(3).toInt()));
        }
    }
    document->setMergedRanges(merges);
    return true;
}

} // namespace report
} // namespace arp
