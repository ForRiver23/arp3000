#ifndef ARP_HISTORY_TABLE_OUTPUT_H
#define ARP_HISTORY_TABLE_OUTPUT_H

#include <QList>
#include <QString>
#include <QStringList>

class QWidget;

namespace arp {
namespace history {

/* 导出和打印用的一张表：标题、几行说明（时间范围、粒度、打印时间）、表头、行、表尾几行。 */
struct OutputTable {
    QString title;
    QStringList notes;
    QStringList header;
    QList<QStringList> rows;
    QList<QStringList> footer;
};

/* CSV：UTF-8 带 BOM（中文 Windows 的 Excel 靠它认出 UTF-8）、CRLF，含逗号、引号、换行的字段加引号。
 * 表尾空一行后接在后面。 */
bool writeCsv(const QString &path, const OutputTable &table, QString *error);
/* 打印用的 HTML：标题居中，说明，细线表格，表尾。文字全部转义。 */
QString tableHtml(const OutputTable &table);
/* 打印预览（横向可选），在预览里选打印机打印。 */
void previewTable(QWidget *parent, const OutputTable &table, bool landscape);

}  // namespace history
}  // namespace arp

#endif
