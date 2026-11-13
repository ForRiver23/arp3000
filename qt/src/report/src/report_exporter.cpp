#include "arp/report/report_exporter.h"

#include "arp/report/report_constants.h"
#include "arp/report/report_document.h"

#include <QFile>
#include <QMarginsF>
#include <QObject>
#include <QPageLayout>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSaveFile>
#include <QStringList>
#include <QTextDocument>

namespace arp {
namespace report {

namespace {

QString csvField(const QString &text)
{
    if (!text.contains(QLatin1Char(',')) && !text.contains(QLatin1Char('"')) && !text.contains(QLatin1Char('\n'))
        && !text.contains(QLatin1Char('\r'))) {
        return text;
    }
    QString quoted = text;
    quoted.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + quoted + QLatin1Char('"');
}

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
    case kCellTypeSignal:
        return QObject::tr("%1·%2").arg(cell.signalName.isEmpty() ? QString::number(cell.linkId) : cell.signalName,
                                         valueTypeTitle(cell.valueType));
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
            fields.append(csvField(cellText(document, row, col, runValues)));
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
            const ReportCell &cell = document.cellAt(row, col);
            const bool number = runValues
                                && (cell.cellType == kCellTypeSignal || cell.cellType == kCellTypeFormula
                                    || cell.cellType == kCellTypeStaticNumber);
            html += number ? QStringLiteral("<td align=\"right\">") : QStringLiteral("<td>");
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
    QTextDocument text;
    text.setHtml(toHtml(document, runValues, title));
    text.setPageSize(writer.pageLayout().paintRectPixels(writer.resolution()).size());
    QPainter painter;
    if (!painter.begin(&writer)) {
        if (error != nullptr) {
            *error = QObject::tr("无法写 PDF：%1").arg(filePath);
        }
        return false;
    }
    /* 按页画：每页平移到该页的内容，裁到页面大小。 */
    const QSizeF page = text.pageSize();
    const int pages = text.pageCount();
    for (int i = 0; i < pages; ++i) {
        if (i > 0) {
            writer.newPage();
        }
        painter.save();
        painter.translate(0, -page.height() * i);
        text.drawContents(&painter, QRectF(0, page.height() * i, page.width(), page.height()));
        painter.restore();
    }
    return painter.end();
}

} // namespace report
} // namespace arp
