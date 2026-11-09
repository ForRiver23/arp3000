#ifndef ARP_CANVAS_DECISION_SIGNAL_PANEL_H
#define ARP_CANVAS_DECISION_SIGNAL_PANEL_H

#include "canvas_db_session.h"
#include "canvas_document.h"
#include "canvas_save_service.h"
#include "decision_policy_codec.h"
#include "wiring_scene.h"

#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

namespace arp {
namespace canvas {

class DecisionSignalPanel : public QWidget {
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
    void onPolicyChanged();

private:
    void loadFromElement(const CanvasElement &element);
    bool selectedElement(CanvasElement *element) const;
    void reloadSignalCombo();
    void loadEffectsFromRemark(const QString &remark);
    DecisionStateEffect effectFromUi(int state) const;
    QString buildRemarkFromUi() const;

    CanvasDocument *document_;
    WiringScene *scene_;
    MockCanvasDbSession *db_;
    CanvasSaveService *saveService_;
    QString selectedId_;

    QComboBox *signalKindCombo_;
    QComboBox *signalCombo_;
    QComboBox *grpCombo_;
    QComboBox *policyCombo_;
    QComboBox *symbolFileCombo_;
    QCheckBox *recolorCheck_;
    QCheckBox *blinkCheck_;
    QCheckBox *hideCheck_;
    QCheckBox *lampCheck_;
    QCheckBox *morphCheck_;
    QSpinBox *previewStateSpin_;
    QLabel *previewHint_;
    QPushButton *applyButton_;
    QPushButton *previewButton_;
    QPushButton *saveButton_;
};

} // namespace canvas
} // namespace arp

#endif
