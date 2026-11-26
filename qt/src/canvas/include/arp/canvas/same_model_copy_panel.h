#ifndef ARP_CANVAS_SAME_MODEL_COPY_PANEL_H
#define ARP_CANVAS_SAME_MODEL_COPY_PANEL_H

#include "arp/canvas/export.h"

#include "canvas_save_service.h"
#include "equip_point_catalog.h"
#include "same_model_copy_service.h"
#include "wiring_scene.h"

#include <QAbstractTableModel>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTableView;

namespace arp {
namespace canvas {

class CanvasDocument;
class ICanvasDbSession;

class ARP_CANVAS_EXPORT RemapPreviewModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit RemapPreviewModel(QObject *parent = 0);

    void setRows(const QList<SameModelRemapRow> &rows);
    const QList<SameModelRemapRow> &rows() const { return rows_; }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    QList<SameModelRemapRow> rows_;
};

class ARP_CANVAS_EXPORT SameModelCopyPanel : public QWidget {
    Q_OBJECT

public:
    explicit SameModelCopyPanel(QWidget *parent = 0);

    void setContext(CanvasDocument *document,
                    WiringScene *scene,
                    IEquipPointCatalog *catalog,
                    CanvasSaveService *saveService);

    void refreshSourceEquips();

signals:
    void copyApplied();

private slots:
    void onCaptureTemplate();
    void onPreview();
    void onConfirm();
    void onTargetChanged();

private:
    void refreshTargets();
    void invalidatePreview(const QString &reason);

    CanvasDocument *document_;
    WiringScene *scene_;
    IEquipPointCatalog *catalog_;
    CanvasSaveService *saveService_;
    SameModelCopyService copyService_;

    SameModelTemplate template_;
    bool hasTemplate_;
    bool previewReady_;
    bool suppressTargetChange_;
    qint64 previewTargetId_;

    QComboBox *sourceEquipCombo_;
    QComboBox *targetEquipCombo_;
    QPushButton *captureButton_;
    QPushButton *previewButton_;
    QPushButton *confirmButton_;
    RemapPreviewModel *previewModel_;
    QTableView *previewView_;
    QLabel *previewSummary_;
};

} // namespace canvas
} // namespace arp

#endif
