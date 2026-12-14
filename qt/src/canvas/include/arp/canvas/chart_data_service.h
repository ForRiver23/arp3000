#ifndef ARP_CANVAS_CHART_DATA_SERVICE_H
#define ARP_CANVAS_CHART_DATA_SERVICE_H

#include "arp/canvas/export.h"

#include "scene_data.h"
#include "chart_schema_records.h"
#include "equip_point_catalog.h"

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT ChartDataService {
public:
    ChartDataService();
    explicit ChartDataService(const EquipPointCatalog *catalog);

    bool bindRealtimeFromAnalog(Element *element, const PointBinding &binding) const;

    bool loadHistoryPreview(const ChartElementConfig &chart, ChartPreviewSeries *series, QString *error) const;
    bool loadStatisticPreview(const ChartElementConfig &chart, ChartPreviewSeries *series, QString *error) const;

    static ChartPreviewSeries placeholderSeries(const QString &title);

private:
    const EquipPointCatalog *catalog_;
};

} // namespace canvas
} // namespace arp

#endif
