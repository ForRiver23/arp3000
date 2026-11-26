#ifndef ARP_CANVAS_DECISION_SIGNAL_PANEL_H
#define ARP_CANVAS_DECISION_SIGNAL_PANEL_H

#include "arp/canvas/export.h"

#include "canvas_db_session.h"
#include "canvas_document.h"
#include "canvas_save_service.h"
#include "wiring_scene.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace arp {
namespace canvas {

class ARP_CANVAS_EXPORT DecisionSignalPanel : public QWidget {
    Q_OBJECT

public:
    explicit DecisionSignalPanel(QWidget *parent = 0);

    void setContext(CanvasDocument *document,
                    WiringScene *scene,
                    MockCanvasDbSession *db,
                    CanvasSaveService *saveService);
    void setSelectedElementId(const QString &elementId);

private slots:
    void onApply();
    void onPreview();
    void onSavePolicyRef();
    void onSignalKindChanged();
    void onGroupChanged();

private:
    void loadFromElement(const CanvasElement &element);
    bool selectedElement(CanvasElement *element) const;
    void reloadSignalCombo();
    void reloadPolicySummary();
    void fileIdsForGroup(qint64 grpId, qint64 *fileOff, qint64 *fileOn) const;

    CanvasDocument *document_;
    WiringScene *scene_;
    MockCanvasDbSession *db_;
    CanvasSaveService *saveService_;
    QString selectedId_;

    QComboBox *signalKindCombo_;
    QComboBox *signalCombo_;
    QComboBox *grpCombo_;
    QLabel *policySummary_;
    QSpinBox *previewStateSpin_;
    QLabel *previewHint_;
    QPushButton *applyButton_;
    QPushButton *previewButton_;
    QPushButton *saveButton_;
};

} // namespace canvas
} // namespace arp

#endif
