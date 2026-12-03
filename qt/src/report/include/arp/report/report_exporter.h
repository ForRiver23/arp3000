#ifndef ARP_REPORT_REPORT_EXPORTER_H
#define ARP_REPORT_REPORT_EXPORTER_H

#include "arp/report/export.h"

#include <QByteArray>
#include <QString>

namespace arp {
namespace report {

class ReportDocument;

/*
 * 报表导出。runValues 为真时导出运行结果（缺数为 *），否则导出设计内容（公式原文、信号名）。
 * title 是标题行，通常是「报表名 周期」。
 *  - CSV：UTF-8，开头带 BOM（中文 Windows 上的 Excel 靠它认出 UTF-8，否则按 GBK 打开成乱码），
 *    行尾 CRLF，按 RFC 4180 给含逗号、引号、换行的字段加引号。
 *  - HTML：UTF-8 的整页，表格加标题，所有文字转义。
 *  - PDF：同一份 HTML 经 QTextDocument 画到 QPdfWriter（Qt Gui），A4 纵向。
 * 打印：Qt 的打印模块（PrintSupport）不在本项目允许的模块里，所以打印用导出的 PDF。
 */
class ARP_REPORT_EXPORT ReportExporter {
public:
    static QByteArray toCsv(const ReportDocument &document, bool runValues);
    static QString toHtml(const ReportDocument &document, bool runValues, const QString &title);

    static bool exportCsv(const ReportDocument &document, bool runValues, const QString &filePath,
                          QString *error);
    static bool exportHtml(const ReportDocument &document, bool runValues, const QString &title,
                           const QString &filePath, QString *error);
    static bool exportPdf(const ReportDocument &document, bool runValues, const QString &title,
                          const QString &filePath, QString *error);

    /* 单元格在导出里的文字。 */
    static QString cellText(const ReportDocument &document, int row, int col, bool runValues);
};

} // namespace report
} // namespace arp

#endif
