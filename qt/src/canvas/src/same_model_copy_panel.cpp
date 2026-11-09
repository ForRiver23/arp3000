#include "arp_canvas/same_model_copy_panel.h"

#include "arp_canvas/canvas_i18n.h"
#include "arp_canvas/canvas_save_service.h"

#include <QComboBox>
#include <QGroupBox>
#include <QLabel>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QBrush>
#include <QColor>
#include <QHeaderView>
#include <QTableView>
#include <QVBoxLayout>

namespace arp {
namespace canvas {

RemapPreviewModel::RemapPreviewModel(QObject *parent) : QAbstractTableModel(parent) {}

void RemapPreviewModel::setRows(const QList<SameModelRemapRow> &rows)
{
    beginResetModel();
    rows_ = rows;
    endResetModel();
}

int RemapPreviewModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return rows_.size();
}

int RemapPreviewModel::columnCount(const QModelIndex &parent) const
{
    (void)parent;
    return 6;
}

QVariant RemapPreviewModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return QVariant();
    }
    const SameModelRemapRow &row = rows_.at(index.row());
    if (role == Qt::ForegroundRole && !row.ok) {
        return QBrush(QColor(180, 40, 40));
    }
    if (role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (index.column()) {
    case 0:
        return row.elementLabel;
    case 1:
        return row.tableName;
    case 2:
        return row.sourceSignalId;
    case 3:
        return row.ok ? QVariant::fromValue(row.targetSignalId) : QVariant();
    case 4:
        return row.targetPointId;
    case 5:
        return row.ok ? tr("OK") : row.errorText;
    default:
        break;
    }
    return QVariant();
}

QVariant RemapPreviewModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    if (section == 0) return tr("Symbol");
    if (section == 1) return tr("Table");
    if (section == 2) return tr("Source ID");
    if (section == 3) return tr("Target ID");
    if (section == 4) return tr("Point");
    if (section == 5) return tr("Status");
    return QVariant();
}

SameModelCopyPanel::SameModelCopyPanel(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(0),
      catalog_(0),
      saveService_(0),
      copyService_(0),
      hasTemplate_(false),
      previewReady_(false),
      suppressTargetChange_(false),
      previewTargetId_(0),
      sourceEquipCombo_(new QComboBox(this)),
      targetEquipCombo_(new QComboBox(this)),
      captureButton_(new QPushButton(tr("Copy bound symbols"), this)),
      previewButton_(new QPushButton(tr("Preview remap"), this)),
      confirmButton_(new QPushButton(tr("Confirm paste"), this)),
      previewModel_(new RemapPreviewModel(this)),
      previewView_(new QTableView(this)),
      previewSummary_(new QLabel(this))
{
    previewView_->setModel(previewModel_);
    previewView_->horizontalHeader()->setStretchLastSection(true);
    previewSummary_->setWordWrap(true);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->addWidget(new QLabel(tr("Same model copy"), this));
    layout->addWidget(new QLabel(tr("Source equipment"), this));
    layout->addWidget(sourceEquipCombo_);
    layout->addWidget(captureButton_);
    layout->addWidget(new QLabel(tr("Target equipment"), this));
    layout->addWidget(targetEquipCombo_);
    layout->addWidget(previewButton_);
    layout->addWidget(previewSummary_);
    layout->addWidget(previewView_, 1);
    layout->addWidget(confirmButton_);
    setLayout(layout);

    connect(captureButton_, SIGNAL(clicked()), this, SLOT(onCaptureTemplate()));
    connect(previewButton_, SIGNAL(clicked()), this, SLOT(onPreview()));
    connect(confirmButton_, SIGNAL(clicked()), this, SLOT(onConfirm()));
    connect(targetEquipCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onTargetChanged()));
}

void SameModelCopyPanel::setContext(CanvasDocument *document,
                                    WiringScene *scene,
                                    IEquipPointCatalog *catalog,
                                    CanvasSaveService *saveService)
{
    document_ = document;
    scene_ = scene;
    catalog_ = catalog;
    saveService_ = saveService;
    copyService_ = SameModelCopyService(catalog);
    refreshSourceEquips();
}

void SameModelCopyPanel::refreshSourceEquips()
{
    sourceEquipCombo_->clear();
    targetEquipCombo_->clear();
    previewModel_->setRows(QList<SameModelRemapRow>());
    previewSummary_->clear();
    hasTemplate_ = false;
    previewReady_ = false;
    previewTargetId_ = 0;
    if (document_ == 0) {
        return;
    }
    const QList<qint64> ids = copyService_.sourceEquipIdsOnDiagram(*document_);
    for (int i = 0; i < ids.size(); ++i) {
        CfgEquipRow row;
        if (catalog_ != 0 && catalog_->findEquip(ids.at(i), &row)) {
            sourceEquipCombo_->addItem(tr("EQUIP %1 (%2)").arg(row.EQUIPID).arg(row.EQUIPNAME),
                                       QVariant::fromValue(row.EQUIPID));
        }
    }
}

void SameModelCopyPanel::invalidatePreview(const QString &reason)
{
    previewReady_ = false;
    previewTargetId_ = 0;
    previewModel_->setRows(QList<SameModelRemapRow>());
    if (!reason.isEmpty()) {
        previewSummary_->setText(reason);
    }
}

void SameModelCopyPanel::onTargetChanged()
{
    if (suppressTargetChange_) {
        return;
    }
    invalidatePreview(tr("Target changed. Refresh the remap preview before confirm."));
}

void SameModelCopyPanel::refreshTargets()
{
    suppressTargetChange_ = true;
    targetEquipCombo_->clear();
    if (hasTemplate_) {
        const QList<CfgEquipRow> targets = copyService_.targetEquipsSameModel(template_);
        for (int i = 0; i < targets.size(); ++i) {
            targetEquipCombo_->addItem(tr("EQUIP %1 (%2)").arg(targets.at(i).EQUIPID).arg(targets.at(i).EQUIPNAME),
                                     QVariant::fromValue(targets.at(i).EQUIPID));
        }
    }
    suppressTargetChange_ = false;
    invalidatePreview(tr("Refresh the remap preview for the selected target before confirm."));
}

void SameModelCopyPanel::onCaptureTemplate()
{
    if (document_ == 0) {
        return;
    }
    const qint64 sourceId = sourceEquipCombo_->currentData().toLongLong();
    QString error;
    if (!copyService_.buildTemplate(*document_, sourceId, QStringList(), &template_, &error)) {
        QMessageBox::warning(this, tr("Copy failed"), error);
        return;
    }
    hasTemplate_ = true;
    refreshTargets();
}

void SameModelCopyPanel::onPreview()
{
    if (document_ == 0 || !hasTemplate_) {
        return;
    }
    const qint64 targetId = targetEquipCombo_->currentData().toLongLong();
    QList<SameModelRemapRow> rows;
    QString error;
    if (!copyService_.previewRemap(*document_, template_, targetId, &rows, &error)) {
        invalidatePreview(error);
        QMessageBox::warning(this, tr("Preview failed"), error);
        return;
    }
    previewModel_->setRows(rows);
    previewReady_ = true;
    previewTargetId_ = targetId;
    int missing = 0;
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).ok) {
            ++missing;
        }
    }
  if (missing > 0) {
        previewSummary_->setText(tr("%1 mapping row(s) missing on target (see red rows).")
                                     .arg(missing));
    } else if (rows.isEmpty()) {
        previewSummary_->setText(tr("No mappings to preview."));
    } else {
        previewSummary_->setText(tr("All %1 point mappings resolved via CFGUNITMODEL.").arg(rows.size()));
    }
}

void SameModelCopyPanel::onConfirm()
{
    if (document_ == 0 || saveService_ == 0 || !hasTemplate_) {
        return;
    }
    const qint64 targetId = targetEquipCombo_->currentData().toLongLong();
    if (!previewReady_ || previewTargetId_ != targetId) {
        QMessageBox::warning(this,
                             tr("Preview required"),
                             tr("Refresh the remap preview for this target before confirm."));
        return;
    }
    const QList<SameModelRemapRow> rows = previewModel_->rows();
    for (int i = 0; i < rows.size(); ++i) {
        if (!rows.at(i).ok) {
            QMessageBox::warning(this, tr("Paste blocked"), tr("Fix missing target points before confirm."));
            return;
        }
    }
    QString error;
    if (!copyService_.applyCopy(document_, template_, targetId, rows, QPointF(160.0, 40.0), &error)) {
        QMessageBox::warning(this, tr("Paste failed"), error);
        return;
    }
    if (scene_ != 0) {
        scene_->rebuildFromDocument();
    }
    CanvasSaveOptions options;
    options.modifyUser = QString::fromLatin1("canvas");
    options.saveUser = QString::fromLatin1("canvas");
    options.indexType = 2;
    if (!saveService_->saveDocument(document_, options, &error)) {
        QMessageBox::warning(this, tr("Save failed"), error);
        return;
    }
    QMessageBox::information(this, tr("Paste succeeded"), tr("Bindings written via version channel."));
    emit copyApplied();
    refreshSourceEquips();
}

} // namespace canvas
} // namespace arp
