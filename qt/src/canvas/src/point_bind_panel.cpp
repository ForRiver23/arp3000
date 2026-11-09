#include "arp_canvas/point_bind_panel.h"

#include "arp_canvas/canvas_document.h"
#include "arp_canvas/wiring_scene.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSizePolicy>
#include <QTableView>
#include <QVBoxLayout>
#include <QHeaderView>

namespace arp {
namespace canvas {

PointPickerModel::PointPickerModel(QObject *parent) : QAbstractTableModel(parent), kind_(PointTableKind::RtAnalog) {}

void PointPickerModel::setAnalogRows(const QList<RtAnalogRow> &rows)
{
    beginResetModel();
    analog_ = rows;
    endResetModel();
}

void PointPickerModel::setDigitalRows(const QList<RtDigitalRow> &rows)
{
    beginResetModel();
    digital_ = rows;
    endResetModel();
}

void PointPickerModel::setControlRows(const QList<RtControlRow> &rows)
{
    beginResetModel();
    control_ = rows;
    endResetModel();
}

void PointPickerModel::setPowerRows(const QList<RtPowerRow> &rows)
{
    beginResetModel();
    power_ = rows;
    endResetModel();
}

void PointPickerModel::setSetRows(const QList<ArpSetRow> &rows)
{
    beginResetModel();
    set_ = rows;
    endResetModel();
}

void PointPickerModel::setTableKind(PointTableKind kind)
{
    beginResetModel();
    kind_ = kind;
    endResetModel();
}

int PointPickerModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    switch (kind_) {
    case PointTableKind::RtAnalog:
        return analog_.size();
    case PointTableKind::RtDigital:
        return digital_.size();
    case PointTableKind::RtControl:
        return control_.size();
    case PointTableKind::RtPower:
        return power_.size();
    case PointTableKind::ArpSet:
        return set_.size();
    }
    return 0;
}

int PointPickerModel::columnCount(const QModelIndex &parent) const
{
    (void)parent;
    return 4;
}

QVariant PointPickerModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || role != Qt::DisplayRole) {
        return QVariant();
    }
    switch (kind_) {
    case PointTableKind::RtAnalog: {
        if (index.row() >= analog_.size()) {
            return QVariant();
        }
        const RtAnalogRow &row = analog_.at(index.row());
        if (index.column() == 0) return row.YCSIGNALID;
        if (index.column() == 1) return row.YCSIGNALNAME;
        if (index.column() == 2) return row.POINTID;
        if (index.column() == 3) return row.EQUIPID;
        break;
    }
    case PointTableKind::RtDigital: {
        if (index.row() >= digital_.size()) {
            return QVariant();
        }
        const RtDigitalRow &row = digital_.at(index.row());
        if (index.column() == 0) return row.YXSIGNALID;
        if (index.column() == 1) return row.YXSIGNALNAME;
        if (index.column() == 2) return row.POINTID;
        if (index.column() == 3) return row.EQUIPID;
        break;
    }
    case PointTableKind::RtControl: {
        if (index.row() >= control_.size()) {
            return QVariant();
        }
        const RtControlRow &row = control_.at(index.row());
        if (index.column() == 0) return row.CTRLSIGNALID;
        if (index.column() == 1) return row.CTRLSIGNALNAME;
        if (index.column() == 2) return QVariant();
        if (index.column() == 3) return row.EQUIPID;
        break;
    }
    case PointTableKind::RtPower: {
        if (index.row() >= power_.size()) {
            return QVariant();
        }
        const RtPowerRow &row = power_.at(index.row());
        if (index.column() == 0) return row.YMSIGNALID;
        if (index.column() == 1) return row.YMSIGNALNAME;
        if (index.column() == 2) return row.POINTID;
        if (index.column() == 3) return row.EQUIPID;
        break;
    }
    case PointTableKind::ArpSet: {
        if (index.row() >= set_.size()) {
            return QVariant();
        }
        const ArpSetRow &row = set_.at(index.row());
        if (index.column() == 0) return row.YSSIGNALID;
        if (index.column() == 1) return row.YSSIGNALNAME;
        if (index.column() == 2) return row.POINTID;
        if (index.column() == 3) return row.EQUIPID;
        break;
    }
    }
    return QVariant();
}

QVariant PointPickerModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    if (section == 0) {
        return tr("信号号");
    }
    if (section == 1) {
        return tr("名称");
    }
    if (section == 2) {
        return tr("点号");
    }
    if (section == 3) {
        return tr("装置");
    }
    return QVariant();
}

bool PointPickerModel::fetchSelection(int row, PointTableKind *kind, qint64 *signalId, QString *signalName, qint64 *pointId) const
{
    if (kind != 0) {
        *kind = kind_;
    }
    switch (kind_) {
    case PointTableKind::RtAnalog:
        if (row < 0 || row >= analog_.size()) return false;
        if (signalId != 0) *signalId = analog_.at(row).YCSIGNALID;
        if (signalName != 0) *signalName = analog_.at(row).YCSIGNALNAME;
        if (pointId != 0) *pointId = analog_.at(row).POINTID;
        return true;
    case PointTableKind::RtDigital:
        if (row < 0 || row >= digital_.size()) return false;
        if (signalId != 0) *signalId = digital_.at(row).YXSIGNALID;
        if (signalName != 0) *signalName = digital_.at(row).YXSIGNALNAME;
        if (pointId != 0) *pointId = digital_.at(row).POINTID;
        return true;
    case PointTableKind::RtControl:
        if (row < 0 || row >= control_.size()) return false;
        if (signalId != 0) *signalId = control_.at(row).CTRLSIGNALID;
        if (signalName != 0) *signalName = control_.at(row).CTRLSIGNALNAME;
        if (pointId != 0) *pointId = 0;
        return true;
    case PointTableKind::RtPower:
        if (row < 0 || row >= power_.size()) return false;
        if (signalId != 0) *signalId = power_.at(row).YMSIGNALID;
        if (signalName != 0) *signalName = power_.at(row).YMSIGNALNAME;
        if (pointId != 0) *pointId = power_.at(row).POINTID;
        return true;
    case PointTableKind::ArpSet:
        if (row < 0 || row >= set_.size()) return false;
        if (signalId != 0) *signalId = set_.at(row).YSSIGNALID;
        if (signalName != 0) *signalName = set_.at(row).YSSIGNALNAME;
        if (pointId != 0) *pointId = set_.at(row).POINTID;
        return true;
    }
    return false;
}

bool PointPickerModel::fetchEquipMeta(int row, qint64 *equipId, qint64 *unitId, qint64 *unitModelId) const
{
    switch (kind_) {
    case PointTableKind::RtAnalog:
        if (row < 0 || row >= analog_.size()) return false;
        if (equipId != 0) *equipId = analog_.at(row).EQUIPID;
        if (unitId != 0) *unitId = analog_.at(row).UNITID;
        if (unitModelId != 0) *unitModelId = analog_.at(row).UNITMODELID;
        return true;
    case PointTableKind::RtDigital:
        if (row < 0 || row >= digital_.size()) return false;
        if (equipId != 0) *equipId = digital_.at(row).EQUIPID;
        if (unitId != 0) *unitId = digital_.at(row).UNITID;
        if (unitModelId != 0) *unitModelId = digital_.at(row).UNITMODELID;
        return true;
    case PointTableKind::RtControl:
        if (row < 0 || row >= control_.size()) return false;
        if (equipId != 0) *equipId = control_.at(row).EQUIPID;
        if (unitId != 0) *unitId = control_.at(row).UNITID;
        if (unitModelId != 0) *unitModelId = control_.at(row).UNITMODELID;
        return true;
    case PointTableKind::RtPower:
        if (row < 0 || row >= power_.size()) return false;
        if (equipId != 0) *equipId = power_.at(row).EQUIPID;
        if (unitId != 0) *unitId = power_.at(row).UNITID;
        if (unitModelId != 0) *unitModelId = power_.at(row).UNITMODELID;
        return true;
    case PointTableKind::ArpSet:
        if (row < 0 || row >= set_.size()) return false;
        if (equipId != 0) *equipId = set_.at(row).EQUIPID;
        if (unitId != 0) *unitId = set_.at(row).UNITID;
        if (unitModelId != 0) *unitModelId = set_.at(row).UNITMODELID;
        return true;
    }
    return false;
}

PointBindPanel::PointBindPanel(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(0),
      pickerModel_(new PointPickerModel(this)),
      tableKindCombo_(new QComboBox(this)),
      tableView_(new QTableView(this)),
      currentBindingLabel_(new QLabel(this)),
      applyButton_(new QPushButton(tr("绑定到图元"), this)),
      clearButton_(new QPushButton(tr("清除绑点"), this))
{
    tableKindCombo_->addItem(tr("遥测"));
    tableKindCombo_->addItem(tr("遥信"));
    tableKindCombo_->addItem(tr("遥控"));
    tableKindCombo_->addItem(tr("遥脉"));
    tableKindCombo_->addItem(tr("遥设"));
    tableKindCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    tableKindCombo_->setMinimumContentsLength(24);

    tableView_->setModel(pickerModel_);
    tableView_->horizontalHeader()->setStretchLastSection(true);
    tableView_->setMinimumHeight(120);
    tableView_->setMaximumHeight(160);
    tableView_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setSelectionMode(QAbstractItemView::SingleSelection);

    currentBindingLabel_->setWordWrap(true);
    applyButton_->setMinimumWidth(120);
    clearButton_->setMinimumWidth(120);

    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setSizeConstraint(QLayout::SetMinimumSize);
    layout->setSpacing(6);
    QLabel *tableTitle = new QLabel(tr("点表"), this);
    tableTitle->setWordWrap(true);
    layout->addWidget(tableTitle);
    layout->addWidget(tableKindCombo_);
    layout->addWidget(tableView_);
    layout->addWidget(currentBindingLabel_);
    QVBoxLayout *buttons = new QVBoxLayout();
    buttons->addWidget(applyButton_);
    buttons->addWidget(clearButton_);
    layout->addLayout(buttons);
    setLayout(layout);

    connect(tableKindCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onTableKindChanged(int)));
    connect(applyButton_, SIGNAL(clicked()), this, SLOT(onApplyBinding()));
    connect(clearButton_, SIGNAL(clicked()), this, SLOT(onClearBinding()));
}

void PointBindPanel::setDocument(CanvasDocument *document)
{
    document_ = document;
}

void PointBindPanel::setScene(WiringScene *scene)
{
    scene_ = scene;
}

void PointBindPanel::setPointTables(const QList<RtAnalogRow> &analog,
                                    const QList<RtDigitalRow> &digital,
                                    const QList<RtControlRow> &control,
                                    const QList<RtPowerRow> &power,
                                    const QList<ArpSetRow> &set)
{
    pickerModel_->setAnalogRows(analog);
    pickerModel_->setDigitalRows(digital);
    pickerModel_->setControlRows(control);
    pickerModel_->setPowerRows(power);
    pickerModel_->setSetRows(set);
}

void PointBindPanel::setSelectedElementId(const QString &elementId)
{
    selectedElementId_ = elementId;
    if (document_ == 0 || elementId.isEmpty()) {
        currentBindingLabel_->setText(tr("未选择图元"));
        return;
    }
    const PointBinding *binding = document_->sceneData().bindingForElement(elementId);
    if (binding == 0) {
        currentBindingLabel_->setText(tr("所选图元未绑点"));
        return;
    }
    currentBindingLabel_->setText(
        tr("已绑定：%1 / %2（%3）")
            .arg(pointTableTitle(binding->tableKind))
            .arg(binding->signalId)
            .arg(binding->signalName));
}

void PointBindPanel::onTableKindChanged(int index)
{
    pickerModel_->setTableKind(static_cast<PointTableKind>(index));
}

void PointBindPanel::onApplyBinding()
{
    if (document_ == 0 || selectedElementId_.isEmpty()) {
        return;
    }
    const QModelIndex index = tableView_->currentIndex();
    if (!index.isValid()) {
        return;
    }
    qint64 signalId = 0;
    qint64 pointId = 0;
    QString signalName;
    PointTableKind kind = PointTableKind::RtAnalog;
    if (!pickerModel_->fetchSelection(index.row(), &kind, &signalId, &signalName, &pointId)) {
        return;
    }
    PointBinding binding;
    binding.elementId = selectedElementId_;
    binding.tableKind = kind;
    binding.signalId = signalId;
    binding.signalName = signalName;
    binding.pointId = pointId;
    pickerModel_->fetchEquipMeta(index.row(), &binding.equipId, &binding.unitId, &binding.unitModelId);
    document_->sceneData().setBinding(binding);

    if (document_ != 0) {
        QList<CanvasElement> &elements = document_->sceneData().elements();
        for (int i = 0; i < elements.size(); ++i) {
            if (elements[i].id == selectedElementId_) {
                elements[i].equipId = binding.equipId;
                break;
            }
        }
    }
    setSelectedElementId(selectedElementId_);
    if (scene_ != 0) {
        scene_->rebuildFromDocument();
    }
    emit bindingApplied(selectedElementId_);
}

void PointBindPanel::onClearBinding()
{
    if (document_ == 0 || selectedElementId_.isEmpty()) {
        return;
    }
    document_->sceneData().removeBinding(selectedElementId_);
    setSelectedElementId(selectedElementId_);
    if (scene_ != 0) {
        scene_->rebuildFromDocument();
    }
    emit bindingApplied(selectedElementId_);
}

} // namespace canvas
} // namespace arp
