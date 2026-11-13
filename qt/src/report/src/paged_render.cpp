#include "paged_render.h"

#include <QAbstractTextDocumentLayout>
#include <QPagedPaintDevice>
#include <QPainter>
#include <QTextDocument>

namespace arp {
namespace report {

bool renderPaged(const QString &html, QPagedPaintDevice *device, int copies)
{
    QTextDocument text;
    text.documentLayout()->setPaintDevice(device);
    text.setHtml(html);
    const QSizeF page(device->width(), device->height());
    text.setPageSize(page);
    const int pages = qMax(1, text.pageCount());
    QPainter painter;
    if (!painter.begin(device)) {
        return false;
    }
    bool first = true;
    for (int copy = 0; copy < qMax(1, copies); ++copy) {
        for (int i = 0; i < pages; ++i) {
            if (!first && !device->newPage()) {
                painter.end();
                return false;
            }
            first = false;
            /* 每页平移到该页的内容，并裁到页面大小。 */
            painter.save();
            painter.translate(0, -page.height() * i);
            text.drawContents(&painter, QRectF(0, page.height() * i, page.width(), page.height()));
            painter.restore();
        }
    }
    return painter.end();
}

} // namespace report
} // namespace arp
