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

/* defaultAlign：格里没设水平对齐时用的（取值同 hAlign，0 为不写）。 */
QString htmlCellOpenTag(const ReportCell &cell, const CellSpan &span, int defaultAlign)
{
    QString attrs;
    if (span.rowSpan > 1) {
        attrs += QStringLiteral(" rowspan=\"%1\"").arg(span.rowSpan);
    }
    if (span.colSpan > 1) {
        attrs += QStringLiteral(" colspan=\"%1\"").arg(span.colSpan);
    }
    const int hAlign = cell.hAlign != 0 ? cell.hAlign : defaultAlign;
    if (hAlign == 1) {
        attrs += QStringLiteral(" align=\"left\"");
    } else if (hAlign == 2) {
        attrs += QStringLiteral(" align=\"center\"");
    } else if (hAlign == 3) {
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

/*
 * 存档、导出 HTML、PDF、打印共用的版式：标题和表格居中，细线（相邻格的边线合成一条），只排用到的
 * 范围（后面空着的行列不画，改前一张日报后面拖着几列只有边线的窄条）；中间的空格写一个空格占住
 * 宽高。
 */
QString ReportExporter::toHtml(const ReportDocument &document, bool runValues, const QString &title)
{
    QString html;
    html += QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>%1</title></head>\n<body>\n")
                .arg(title.toHtmlEscaped());
    html += QStringLiteral("<h3 align=\"center\">%1</h3>\n").arg(title.toHtmlEscaped());
    html += QStringLiteral(
        "<table align=\"center\" border=\"1\" cellspacing=\"0\" cellpadding=\"4\" "
        "style=\"border-collapse:collapse\">\n");
    const QRect used = document.usedRange();
    for (int row = 0; row < used.height(); ++row) {
        html += QStringLiteral("<tr>");
        for (int col = 0; col < used.width(); ++col) {
            if (document.isCoveredByMerge(row, col)) {
                continue;
            }
            const ReportCell &cell = document.cellAt(row, col);
            const CellSpan span = document.spanAt(row, col);
            // 没设对齐的格同屏幕上的运行结果（ReportGridModel）：时段和文字结果居中，数值靠右。
            const bool centered =
                runValues && (cell.cellType == kCellTypeTimeLabel || cell.hasRunText);
            const bool number = runValues && !cell.hasRunText
                                && (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
                                    || cell.cellType == kCellTypeStaticNumber);
            const QString text = cellText(document, row, col, runValues);
            html += htmlCellOpenTag(cell, span, centered ? 2 : number ? 3 : 0);
            html += text.isEmpty() ? QStringLiteral("&nbsp;") : text.toHtmlEscaped();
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
