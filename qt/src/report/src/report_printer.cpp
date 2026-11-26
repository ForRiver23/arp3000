#include "arp/report/report_printer.h"

#include "arp/report/report_document.h"
#include "arp/report/report_exporter.h"

#include "paged_render.h"

#include <QMarginsF>
#include <QObject>
#include <QPageSize>
#include <QPrinter>
#include <QSettings>

#include <memory>

namespace arp {
namespace report {

namespace {

QString keyOf(qint64 reportId, const char *name)
{
    return QStringLiteral("report/print/%1/%2").arg(reportId).arg(QLatin1String(name));
}

/* 调用方没给 QSettings 时临时建一个缺省的（组织名、程序名由宿主程序设定）。 */
QSettings *settingsOrDefault(QSettings *settings, std::unique_ptr<QSettings> *owned)
{
    if (settings != nullptr) {
        return settings;
    }
    owned->reset(new QSettings);
    return owned->get();
}

} // namespace

QPageLayout ReportPrinter::defaultPageLayout()
{
    return QPageLayout(QPageSize(QPageSize::A4), QPageLayout::Portrait, QMarginsF(15, 15, 15, 15),
                       QPageLayout::Millimeter);
}

QPageLayout ReportPrinter::loadPageLayout(qint64 reportId, QSettings *settings)
{
    std::unique_ptr<QSettings> owned;
    QSettings *store = settingsOrDefault(settings, &owned);
    QPageLayout layout = defaultPageLayout();
    if (!store->contains(keyOf(reportId, "pageSize"))) {
        return layout;
    }
    const QPageSize::PageSizeId sizeId = static_cast<QPageSize::PageSizeId>(
        store->value(keyOf(reportId, "pageSize")).toInt());
    const QPageLayout::Orientation orientation = store->value(keyOf(reportId, "orientation")).toInt()
                                                         == QPageLayout::Landscape
                                                     ? QPageLayout::Landscape
                                                     : QPageLayout::Portrait;
    const QMarginsF margins(store->value(keyOf(reportId, "left"), 15.0).toDouble(),
                            store->value(keyOf(reportId, "top"), 15.0).toDouble(),
                            store->value(keyOf(reportId, "right"), 15.0).toDouble(),
                            store->value(keyOf(reportId, "bottom"), 15.0).toDouble());
    layout = QPageLayout(QPageSize(sizeId), orientation, QMarginsF(0, 0, 0, 0), QPageLayout::Millimeter);
    layout.setMargins(margins);
    return layout;
}

void ReportPrinter::savePageLayout(qint64 reportId, const QPageLayout &layout, QSettings *settings)
{
    std::unique_ptr<QSettings> owned;
    QSettings *store = settingsOrDefault(settings, &owned);
    const QMarginsF margins = layout.margins(QPageLayout::Millimeter);
    store->setValue(keyOf(reportId, "pageSize"), static_cast<int>(layout.pageSize().id()));
    store->setValue(keyOf(reportId, "orientation"), static_cast<int>(layout.orientation()));
    store->setValue(keyOf(reportId, "left"), margins.left());
    store->setValue(keyOf(reportId, "top"), margins.top());
    store->setValue(keyOf(reportId, "right"), margins.right());
    store->setValue(keyOf(reportId, "bottom"), margins.bottom());
    store->sync();
}

void ReportPrinter::prepare(QPrinter *printer, const ReportDocument &document, const QString &title,
                            QSettings *settings)
{
    printer->setDocName(title);
    printer->setCopyCount(document.printCopies());
    const QPageLayout layout = loadPageLayout(document.meta().REPORTID, settings);
    if (!printer->setPageLayout(layout)) {
        /* 物理打印机不支持已保存的纸张（如 A3）时保留方向和边距，避免整套版面回落。 */
        printer->setPageOrientation(layout.orientation());
        printer->setPageMargins(layout.margins(QPageLayout::Millimeter), QPageLayout::Millimeter);
    }
}

bool ReportPrinter::print(const ReportDocument &document, bool runValues, const QString &title, QPrinter *printer,
                          QString *error)
{
    if (printer == nullptr || !printer->isValid()) {
        if (error != nullptr) {
            *error = QObject::tr("没有可用的打印机。");
        }
        return false;
    }
    /* 打印机自己出份数时只画一份；不支持多份（如输出到 PDF）时逐份重复。 */
    const int copies = printer->supportsMultipleCopies() ? 1 : printer->copyCount();
    if (!renderPaged(ReportExporter::toHtml(document, runValues, title), printer, copies)
        || printer->printerState() == QPrinter::Error) {
        if (error != nullptr) {
            *error = QObject::tr("打印失败，请检查打印机。");
        }
        return false;
    }
    return true;
}

} // namespace report
} // namespace arp
