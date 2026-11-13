#include "arp/report/report_exporter.h"

#include "arp/report/report_constants.h"

#include <QFile>
#include <QObject>
#include <QMessageBox>
#include <QTextDocument>
#include <QTextStream>
#include <QWidget>

namespace arp {
namespace report {

namespace {

QString cellText(const ReportCell &cell, bool runValues)
{
    if (runValues) {
        return cell.runDisplay();
    }
    if (cell.cellType == kCellTypeFormula && !cell.formula.isEmpty()) {
        return cell.formula;
    }
    return cell.text;
}

QString csvEscape(const QString &text)
{
    QString out = text;
    out.replace(QLatin1Char('"'), QString::fromUtf8("\"\""));
    if (out.contains(QLatin1Char(',')) || out.contains(QLatin1Char('"'))) {
        out = QLatin1Char('"') + out + QLatin1Char('"');
    }
    return out;
}

} // namespace

bool ReportExporter::exportCsv(const ReportDocument &document, bool runValues, const QString &filePath,
                               QString *error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != 0) {
            *error = file.errorString();
        }
        return false;
    }
    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    for (int row = 0; row < document.rowCount(); ++row) {
        QStringList cols;
        for (int col = 0; col < document.colCount(); ++col) {
            cols.append(csvEscape(cellText(document.cellAt(row, col), runValues)));
        }
        stream << cols.join(QLatin1String(",")) << QLatin1Char('\n');
    }
    return true;
}

bool ReportExporter::exportHtml(const ReportDocument &document, bool runValues, const QString &filePath,
                                QString *error)
{
    QFile file(filePath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != 0) {
            *error = file.errorString();
        }
        return false;
    }
    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    stream << QString::fromUtf8("<html><head><meta charset=\"utf-8\"><title>报表</title></head><body><table border=\"1\">");
    for (int row = 0; row < document.rowCount(); ++row) {
        stream << QString::fromUtf8("<tr>");
        for (int col = 0; col < document.colCount(); ++col) {
            stream << QString::fromUtf8("<td>") << cellText(document.cellAt(row, col), runValues).toHtmlEscaped()
                   << QString::fromUtf8("</td>");
        }
        stream << QString::fromUtf8("</tr>");
    }
    stream << QString::fromUtf8("</table></body></html>");
    return true;
}

bool ReportExporter::printViaHtmlPreview(const ReportDocument &document, bool runValues, QWidget *parent,
                                         QString *error)
{
    QString tempError;
    const QString path = QString::fromUtf8("/tmp/arp_report_print.html");
    if (!exportHtml(document, runValues, path, &tempError)) {
        if (error != 0) {
            *error = tempError;
        }
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error != 0) {
            *error = file.errorString();
        }
        return false;
    }
    QTextDocument doc;
    doc.setHtml(QString::fromUtf8(file.readAll()));
    QMessageBox box(parent);
    box.setIcon(QMessageBox::Information);
    box.setWindowTitle(QObject::tr("打印"));
    box.setText(QObject::tr("HTML 预览已就绪。请对导出文件使用系统打印：\n%1").arg(path));
    box.setStandardButtons(QMessageBox::Ok);
    box.setButtonText(QMessageBox::Ok, QObject::tr("确定"));
    box.exec();
    Q_UNUSED(doc);
    return true;
}

} // namespace report
} // namespace arp
