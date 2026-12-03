#ifndef ARP_REPORT_REPORT_PRINTER_H
#define ARP_REPORT_REPORT_PRINTER_H

#include "arp/report/export.h"

#include <QPageLayout>
#include <QString>
#include <QtGlobal>

class QPrinter;
class QSettings;

namespace arp {
namespace report {

class ReportDocument;

/*
 * 报表打印（Qt PrintSupport）。内容与导出 HTML 相同，经 QTextDocument 分页后打到打印机。
 * 份数取报表的打印份数；打印机不支持多份时由 Qt 逐份重复打印。
 * 页面设置（纸张、方向、边距）是本机的版面习惯，按报表编号存在 QSettings 里，不进配置库（库里没有对应的列）。
 */
class ARP_REPORT_EXPORT ReportPrinter {
public:
    /* 按报表准备打印机：份数、文档名、本机记住的页面设置。settings 为空时用缺省的 QSettings。 */
    static void prepare(QPrinter *printer, const ReportDocument &document, const QString &title,
                        QSettings *settings = nullptr);

    /* 打印运行结果（runValues 为真）或设计内容。 */
    static bool print(const ReportDocument &document, bool runValues, const QString &title, QPrinter *printer,
                      QString *error);

    /* 缺省版面：A4 纵向，四边 15 毫米。 */
    static QPageLayout defaultPageLayout();
    static QPageLayout loadPageLayout(qint64 reportId, QSettings *settings = nullptr);
    static void savePageLayout(qint64 reportId, const QPageLayout &layout, QSettings *settings = nullptr);
};

} // namespace report
} // namespace arp

#endif
