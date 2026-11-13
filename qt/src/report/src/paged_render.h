#ifndef ARP_REPORT_PAGED_RENDER_H
#define ARP_REPORT_PAGED_RENDER_H

#include <QString>

class QPagedPaintDevice;

namespace arp {
namespace report {

/*
 * 把一页 HTML 按设备的可打印区域分页画到打印机或 PDF 上，重复 copies 份。
 * 排版以设备为准（字号按设备分辨率换算），所以 1200 dpi 的 PDF 里字也是正常大小。
 * 打印机自己支持多份时调用方传 1，由打印机出份数；不支持时由这里逐份重复。
 */
bool renderPaged(const QString &html, QPagedPaintDevice *device, int copies);

} // namespace report
} // namespace arp

#endif
