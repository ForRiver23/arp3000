#include "arp_canvas/chart_data_service.h"

#include "arp_canvas/canvas_i18n.h"

#include <QDataStream>
#include <QtMath>

namespace arp {
namespace canvas {

ChartDataService::ChartDataService() : catalog_(0) {}

ChartDataService::ChartDataService(const IEquipPointCatalog *catalog) : catalog_(catalog) {}

ChartPreviewSeries ChartDataService::placeholderSeries(const QString &title)
{
    ChartPreviewSeries series;
    series.title = title;
    series.placeholder = true;
    for (int i = 0; i < 24; ++i) {
        series.values.append(50.0 + 10.0 * qSin(i * 0.5));
    }
    return series;
}

bool ChartDataService::bindRealtimeFromAnalog(CanvasElement *element, const PointBinding &binding) const
{
    if (element == 0 || catalog_ == 0 || binding.tableKind != PointTableKind::RtAnalog) {
        return false;
    }
    RtAnalogRow row;
    if (!catalog_->findAnalog(binding.signalId, &row)) {
        return false;
    }
    element->chart.analogSignalId = binding.signalId;
    element->chart.linkId = binding.signalId;
    element->chart.storeMode = row.STOREMODE;
    element->chart.storePeriod = row.STOREPERIOD;
    return true;
}

static bool decodeCurveValues(const QByteArray &blob, QList<double> *values)
{
    if (values == 0 || blob.isEmpty()) {
        return false;
    }
    QDataStream stream(blob);
    stream.setVersion(QDataStream::Qt_5_0);
    qint32 count = 0;
    stream >> count;
    if (count <= 0 || count > 10000) {
        return false;
    }
    for (qint32 i = 0; i < count; ++i) {
        double v = 0.0;
        stream >> v;
        values->append(v);
    }
    return stream.status() == QDataStream::Ok;
}

bool ChartDataService::loadHistoryPreview(const ChartElementConfig &chart,
                                          ChartPreviewSeries *series,
                                          QString *error) const
{
    if (series == 0) {
        return false;
    }
    series->title = canvasTr("History curve");
    if (catalog_ == 0 || chart.dayStoreId <= 0) {
        *series = placeholderSeries(series->title);
        return true;
    }
    HtDayStoreDataRow row;
    if (!catalog_->findDayStore(chart.dayStoreId, &row)) {
        if (error != 0) {
            *error = canvasTr("Day store row not found");
        }
        *series = placeholderSeries(series->title);
        return true;
    }
    if (!decodeCurveValues(row.CURVEVALUE, &series->values)) {
        *series = placeholderSeries(series->title);
        series->placeholder = true;
        return true;
    }
    series->placeholder = false;
    return true;
}

bool ChartDataService::loadStatisticPreview(const ChartElementConfig &chart,
                                            ChartPreviewSeries *series,
                                            QString *error) const
{
    if (series == 0) {
        return false;
    }
    series->title = canvasTr("Statistic chart");
    if (catalog_ == 0 || chart.dayStoreId <= 0) {
        *series = placeholderSeries(series->title);
        return true;
    }
    HtDayStoreDataRow row;
    if (!catalog_->findDayStore(chart.dayStoreId, &row)) {
        if (error != 0) {
            *error = canvasTr("Day store row not found");
        }
        *series = placeholderSeries(series->title);
        return true;
    }
    series->values.clear();
    series->values << row.MAXVALUE << row.MINVALUE << row.AVGVALUE << row.SUMVALUE << row.PEAKVALUE
                   << row.VALLEYVALUE;
    if (series->values.isEmpty()) {
        *series = placeholderSeries(series->title);
        return true;
    }
    series->placeholder = false;
    (void)error;
    return true;
}

} // namespace canvas
} // namespace arp
