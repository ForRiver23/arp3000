#include "arp/history/table_output.h"

#include "arp/history/history_text.h"
#include "arp/ui/csv_text.h"

#include <QFile>
#include <QFileInfo>
#include <QPageLayout>
#include <QPrintPreviewDialog>
#include <QPrinter>
#include <QTextDocument>
#include <QTextStream>

namespace arp {
namespace history {
namespace {

QString htmlRow(const QStringList &cells, const char *tag) {
    QString row = QStringLiteral("<tr>");
    for (int i = 0; i < cells.size(); ++i) {
        row += QStringLiteral("<%1>%2</%1>").arg(QLatin1String(tag), cells.at(i).toHtmlEscaped());
    }
    return row + QStringLiteral("</tr>");
}

}  // namespace

bool writeCsv(const QString &path, const OutputTable &table, QString *error) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error != nullptr) {
            *error = HistoryText::tr("写不了 %1：%2")
                         .arg(QFileInfo(path).fileName(), file.errorString());
        }
        return false;
    }
    QTextStream out(&file);
    out.setCodec("UTF-8");
    out.setGenerateByteOrderMark(true);
    out << arp::ui::csvLine(table.header) << "\r\n";
    for (int i = 0; i < table.rows.size(); ++i) {
        out << arp::ui::csvLine(table.rows.at(i)) << "\r\n";
    }
    if (!table.footer.isEmpty()) {
        out << "\r\n";
        for (int i = 0; i < table.footer.size(); ++i) {
            out << arp::ui::csvLine(table.footer.at(i)) << "\r\n";
        }
    }
    out.flush();
    if (file.error() != QFileDevice::NoError) {
        if (error != nullptr) {
            *error = file.errorString();
        }
        return false;
    }
    return true;
}

QString tableHtml(const OutputTable &table) {
    QString html = QStringLiteral(
                       "<html><head><meta charset=\"utf-8\"/></head><body>"
                       "<h2 align=\"center\">%1</h2>")
                       .arg(table.title.toHtmlEscaped());
    for (int i = 0; i < table.notes.size(); ++i) {
        html += QStringLiteral("<p>%1</p>").arg(table.notes.at(i).toHtmlEscaped());
    }
    html +=
        QStringLiteral("<table border=\"1\" cellspacing=\"0\" cellpadding=\"3\" width=\"100%\">");
    html += htmlRow(table.header, "th");
    for (int i = 0; i < table.rows.size(); ++i) {
        html += htmlRow(table.rows.at(i), "td");
    }
    html += QStringLiteral("</table>");
    if (!table.footer.isEmpty()) {
        html += QStringLiteral(
            "<br/><table border=\"1\" cellspacing=\"0\" cellpadding=\"3\" width=\"100%\">");
        for (int i = 0; i < table.footer.size(); ++i) {
            html += htmlRow(table.footer.at(i), i == 0 ? "th" : "td");
        }
        html += QStringLiteral("</table>");
    }
    return html + QStringLiteral("</body></html>");
}

void previewTable(QWidget *parent, const OutputTable &table, bool landscape) {
    QPrinter printer(QPrinter::HighResolution);
    printer.setPageOrientation(landscape ? QPageLayout::Landscape : QPageLayout::Portrait);
    QPrintPreviewDialog dialog(&printer, parent);
    dialog.setWindowTitle(table.title);
    const QString html = tableHtml(table);
    QObject::connect(&dialog, &QPrintPreviewDialog::paintRequested, [html](QPrinter *target) {
        QTextDocument document;
        document.setHtml(html);
        document.print(target);
    });
    dialog.exec();
}

}  // namespace history
}  // namespace arp
