#ifndef ARP_CANVAS_CHART_BIND_PANEL_H
#define ARP_CANVAS_CHART_BIND_PANEL_H

#include "arp/canvas/export.h"

#include "canvas_document.h"
#include "chart_data_service.h"
#include "wiring_scene.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT ChartBindPanel : public QWidget {
    Q_OBJECT

public:
    explicit ChartBindPanel(QWidget *parent = 0);

    void setContext(CanvasDocument *document, WiringScene *scene, const IEquipPointCatalog *catalog);
    void setSelectedElementId(const QString &elementId);

private slots:
    void onBindAnalog();
    void onPickDayStore();

private:
    void refreshUi();
    void refillDayStoreCombo(qint64 linkId);
    bool selectedChart(CanvasElement *out) const;

    CanvasDocument *document_;
    WiringScene *scene_;
    ChartDataService dataService_;
    const IEquipPointCatalog *catalog_;
    QString selectedId_;
    QLabel *kindLabel_;
    QLabel *analogLabel_;
    QLabel *storeLabel_;
    QLabel *previewLabel_;
    QComboBox *dayStoreCombo_;
    QPushButton *bindAnalogButton_;
    QPushButton *applyDayStoreButton_;
};

} // namespace canvas
} // namespace arp

#endif
