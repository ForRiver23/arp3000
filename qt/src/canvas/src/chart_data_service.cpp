#include "arp/canvas/chart_data_service.h"

#include "arp/canvas/canvas_i18n.h"

#include "arp/hisstore/curve_codec.h"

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

bool ChartDataService::loadHistoryPreview(const ChartElementConfig &chart,
                                          ChartPreviewSeries *series,
                                          QString *error) const
{
    if (series == 0) {
        return false;
    }
    series->title = canvasTr("历史曲线");
    if (catalog_ == 0 || chart.dayStoreId <= 0) {
        *series = placeholderSeries(series->title);
        return true;
    }
    HtDayStoreDataRow row;
    if (!catalog_->findDayStore(chart.dayStoreId, &row)) {
        if (error != 0) {
            *error = canvasTr("未找到日统计行");
        }
        *series = placeholderSeries(series->title);
        return true;
    }
    /* 缺数为 NaN，用 CurveCodec::isMissing 判断；画图时跳过缺数点。 */
    if (!arp::hisstore::CurveCodec::decode(row.CURVEVALUE, &series->values)) {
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
    series->title = canvasTr("统计图");
    if (catalog_ == 0 || chart.dayStoreId <= 0) {
        *series = placeholderSeries(series->title);
        return true;
    }
    HtDayStoreDataRow row;
    if (!catalog_->findDayStore(chart.dayStoreId, &row)) {
        if (error != 0) {
            *error = canvasTr("未找到日统计行");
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
