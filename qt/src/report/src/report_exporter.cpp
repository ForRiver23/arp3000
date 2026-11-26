#include "arp/report/report_exporter.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"
#include "arp/ui/csv_text.h"

#include "paged_render.h"

#include <QFile>
#include <QMarginsF>
#include <QObject>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QSaveFile>
#include <QStringList>

namespace arp {
namespace report {

namespace {

bool writeFile(const QString &filePath, const QByteArray &bytes, QString *error)
{
    /* QSaveFile：写完才替换原文件，中途失败不留下半个文件。 */
    QSaveFile file(filePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        if (error != nullptr) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString htmlCellOpenTag(const ReportCell &cell, const CellSpan &span, bool defaultNumericRight)
{
    QString attrs;
    if (span.rowSpan > 1) {
        attrs += QStringLiteral(" rowspan=\"%1\"").arg(span.rowSpan);
    }
    if (span.colSpan > 1) {
        attrs += QStringLiteral(" colspan=\"%1\"").arg(span.colSpan);
    }
    if (cell.hAlign == 1) {
        attrs += QStringLiteral(" align=\"left\"");
    } else if (cell.hAlign == 2) {
        attrs += QStringLiteral(" align=\"center\"");
    } else if (cell.hAlign == 3 || (cell.hAlign == 0 && defaultNumericRight)) {
        attrs += QStringLiteral(" align=\"right\"");
    }
    if (cell.vAlign == 1) {
        attrs += QStringLiteral(" valign=\"top\"");
    } else if (cell.vAlign == 2) {
        attrs += QStringLiteral(" valign=\"middle\"");
    } else if (cell.vAlign == 3) {
        attrs += QStringLiteral(" valign=\"bottom\"");
    }
    QStringList styles;
    if (cell.bold) {
        styles << QStringLiteral("font-weight:bold");
    }
    if (cell.italic) {
        styles << QStringLiteral("font-style:italic");
    }
    if (cell.underline) {
        styles << QStringLiteral("text-decoration:underline");
    }
    if (cell.fontSize > 0) {
        styles << QStringLiteral("font-size:%1pt").arg(cell.fontSize);
    }
    if (!styles.isEmpty()) {
        attrs += QStringLiteral(" style=\"%1\"").arg(styles.join(QLatin1Char(';')));
    }
    return QStringLiteral("<td%1>").arg(attrs);
}

} // namespace

QString ReportExporter::cellText(const ReportDocument &document, int row, int col, bool runValues)
{
    const ReportCell &cell = document.cellAt(row, col);
    if (runValues) {
        return cell.runDisplay();
    }
    switch (cell.cellType) {
    case kCellTypeFormula:
        return cell.formula;
    case kCellTypeSignal: {
        const QString name = cell.signalName.isEmpty() ? QString::number(cell.linkId) : cell.signalName;
        const QString kind = isStatCellType(cell.statType) ? statTypeTitle(cell.statType)
                                                           : valueTypeTitle(cell.valueType);
        return QObject::tr("%1·%2").arg(name, kind);
    }
    case kCellTypeTimeLabel:
        return QObject::tr("时段 %1").arg(cell.offsetTime);
    default:
        return cell.text;
    }
}

QByteArray ReportExporter::toCsv(const ReportDocument &document, bool runValues)
{
    QByteArray out("\xEF\xBB\xBF");
    for (int row = 0; row < document.rowCount(); ++row) {
        QStringList fields;
        for (int col = 0; col < document.colCount(); ++col) {
            fields.append(arp::ui::csvField(cellText(document, row, col, runValues)));
        }
        out += fields.join(QLatin1Char(',')).toUtf8();
        out += "\r\n";
    }
    return out;
}

QString ReportExporter::toHtml(const ReportDocument &document, bool runValues, const QString &title)
{
    QString html;
    html += QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>%1</title></head>\n<body>\n")
                .arg(title.toHtmlEscaped());
    html += QStringLiteral("<h3>%1</h3>\n").arg(title.toHtmlEscaped());
    html += QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"3\">\n");
    for (int row = 0; row < document.rowCount(); ++row) {
        html += QStringLiteral("<tr>");
        for (int col = 0; col < document.colCount(); ++col) {
            if (document.isCoveredByMerge(row, col)) {
                continue;
            }
            const ReportCell &cell = document.cellAt(row, col);
            const CellSpan span = document.spanAt(row, col);
            const bool number = runValues && !cell.hasRunText
                                && (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
                                    || cell.cellType == kCellTypeStaticNumber);
            html += htmlCellOpenTag(cell, span, number);
            html += cellText(document, row, col, runValues).toHtmlEscaped();
            html += QStringLiteral("</td>");
        }
        html += QStringLiteral("</tr>\n");
    }
    html += QStringLiteral("</table>\n</body></html>\n");
    return html;
}

bool ReportExporter::exportCsv(const ReportDocument &document, bool runValues, const QString &filePath,
                               QString *error)
{
    return writeFile(filePath, toCsv(document, runValues), error);
}

bool ReportExporter::exportHtml(const ReportDocument &document, bool runValues, const QString &title,
                                const QString &filePath, QString *error)
{
    return writeFile(filePath, toHtml(document, runValues, title).toUtf8(), error);
}

bool ReportExporter::exportPdf(const ReportDocument &document, bool runValues, const QString &title,
                               const QString &filePath, QString *error)
{
    QFile probe(filePath);
    if (!probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = probe.errorString();
        }
        return false;
    }
    probe.close();
    QPdfWriter writer(filePath);
    writer.setTitle(title);
    writer.setCreator(QStringLiteral("arp_report"));
    writer.setPageLayout(QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(15, 15, 15, 15),
                                     QPageLayout::Millimeter));
    if (!renderPaged(toHtml(document, runValues, title), &writer, 1)) {
        if (error != nullptr) {
            *error = QObject::tr("无法写 PDF：%1").arg(filePath);
        }
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
