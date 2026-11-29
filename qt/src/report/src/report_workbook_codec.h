#ifndef ARP_REPORT_REPORT_WORKBOOK_CODEC_H
#define ARP_REPORT_REPORT_WORKBOOK_CODEC_H

/*
 * 报表工作簿 JSON 编解码（内部使用），读写 REPORTFILEINFOU.CONTENT（BLOB）。
 * 格式：{"format":"arp3000.report.sheet","version":1,...}（UTF-8）。
 * 保存合并单元格、列宽行高、单元格样式、统计口径、整点分钟偏移、查询区位置，
 * 以及任意长度（> 50 字符）的公式与静态文字；遇非 JSON（如旧 .xls 字节）返回 false 由上层回退。
 * 报表的时间单元格存 RPTTIMECELLU，不进工作簿；模板没有单元格表，withTimeCells 为真时时间单元格
 * 也写进工作簿（"times"），读的时候有就还原。
 */

#include <QByteArray>

namespace arp {
namespace report {

class ReportDocument;

QByteArray encodeReportWorkbook(const ReportDocument &document, bool withTimeCells = false);
bool decodeReportWorkbook(const QByteArray &bytes, ReportDocument *document);

} // namespace report
} // namespace arp

#endif
