#include "arp_canvas/point_bind_panel.h"

#include "arp_canvas/canvas_document.h"
#include "arp_canvas/wiring_scene.h"

#include "arp/symbols/symbol_kind.h"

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

namespace {


QString netStateText(qint64 value)
{
    if (value == 0) {
        return QObject::tr("断线");
    }
    if (value == 1) {
        return QObject::tr("正常");
    }
    return QObject::tr("其他");
}

QString lockStateText(qint64 value)
{
    if (value == 0) {
        return QObject::tr("未闭锁");
    }
    return QObject::tr("已闭锁");
}

QString enabledText(bool on)
{
    return on ? QObject::tr("已开启") : QObject::tr("未开启");
}

} // namespace

PointPickerModel::PointPickerModel(QObject *parent)
    : QAbstractTableModel(parent),
      kind_(PointTableKind::RtAnalog),
      headerMode_(PickerHeaderMode::Point),
      restrictDigital_(false),
      digitalFilterId_(0),
      setpointOnly_(false),
      remoteLocalLock_(0)
{
}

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

void PointPickerModel::setStatusRows(const QList<StatusColumnRow> &rows)
{
    beginResetModel();
    status_ = rows;
    endResetModel();
}

void PointPickerModel::setRemoteLocalLock(qint64 lockValue)
{
    beginResetModel();
    remoteLocalLock_ = lockValue;
    endResetModel();
}

void PointPickerModel::setTableKind(PointTableKind kind)
{
    beginResetModel();
    kind_ = kind;
    endResetModel();
}

void PointPickerModel::setHeaderMode(PickerHeaderMode mode)
{
    headerMode_ = mode;
}

void PointPickerModel::setDigitalFilter(bool restrictToOne, qint64 yxSignalId)
{
    restrictDigital_ = restrictToOne;
    digitalFilterId_ = yxSignalId;
}

void PointPickerModel::setSetpointOnly(bool setpointOnly)
{
    setpointOnly_ = setpointOnly;
}

int PointPickerModel::mappedRow(int viewRow) const
{
    if (viewRow < 0) {
        return -1;
    }
    int seen = 0;
    if (kind_ == PointTableKind::RtDigital) {
        for (int i = 0; i < digital_.size(); ++i) {
            if (restrictDigital_ && digital_.at(i).YXSIGNALID != digitalFilterId_) {
                continue;
            }
            if (seen == viewRow) {
                return i;
            }
            ++seen;
        }
        return -1;
    }
    if (kind_ == PointTableKind::RtControl) {
        for (int i = 0; i < control_.size(); ++i) {
            if (setpointOnly_ && !control_.at(i).hasSettingValue) {
                continue;
            }
            if (seen == viewRow) {
                return i;
            }
            ++seen;
        }
        return -1;
    }
    return viewRow;
}

int PointPickerModel::statusCount() const
{
    int count = 0;
    for (int i = 0; i < status_.size(); ++i) {
        if (status_.at(i).tableKind == kind_) {
            ++count;
        }
    }
    return count;
}

const StatusColumnRow *PointPickerModel::statusAt(int viewRow) const
{
    int seen = 0;
    for (int i = 0; i < status_.size(); ++i) {
        if (status_.at(i).tableKind != kind_) {
            continue;
        }
        if (seen == viewRow) {
            return &status_.at(i);
        }
        ++seen;
    }
    return 0;
}

int PointPickerModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    switch (kind_) {
    case PointTableKind::RtAnalog:
        return analog_.size();
    case PointTableKind::RtDigital: {
        int count = 0;
        for (int i = 0; i < digital_.size(); ++i) {
            if (!restrictDigital_ || digital_.at(i).YXSIGNALID == digitalFilterId_) {
                ++count;
            }
        }
        return count;
    }
    case PointTableKind::RtControl: {
        int count = 0;
        for (int i = 0; i < control_.size(); ++i) {
            if (!setpointOnly_ || control_.at(i).hasSettingValue) {
                ++count;
            }
        }
        return count;
    }
    case PointTableKind::RtPower:
        return power_.size();
    case PointTableKind::ArpSet:
        return set_.size();
    case PointTableKind::NodeStatus:
    case PointTableKind::UnitStatus:
        return statusCount();
    case PointTableKind::SysInfo:
        return 1;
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
        const int row = mappedRow(index.row());
        if (row < 0 || row >= analog_.size()) {
            return QVariant();
        }
        const RtAnalogRow &analog = analog_.at(row);
        if (index.column() == 0) {
            return analog.YCSIGNALID;
        }
        if (index.column() == 1) {
            return analog.YCSIGNALNAME;
        }
        if (index.column() == 2) {
            if (headerMode_ == PickerHeaderMode::AnalogDisplay) {
                return tr("%1 %2 · 品质码 %3")
                    .arg(analog.REALVALUE, 0, 'f', 1)
                    .arg(analog.valueUnitName)
                    .arg(analog.STATUS);
            }
            return analog.POINTID;
        }
        if (index.column() == 3) {
            return analog.EQUIPID;
        }
        break;
    }
    case PointTableKind::RtDigital: {
        const int row = mappedRow(index.row());
        if (row < 0 || row >= digital_.size()) {
            return QVariant();
        }
        const RtDigitalRow &digital = digital_.at(row);
        if (index.column() == 0) {
            return digital.YXSIGNALID;
        }
        if (index.column() == 1) {
            return digital.YXSIGNALNAME;
        }
        if (index.column() == 2) {
            return digital.POINTID;
        }
        if (index.column() == 3) {
            return digital.EQUIPID;
        }
        break;
    }
    case PointTableKind::RtControl: {
        const int row = mappedRow(index.row());
        if (row < 0 || row >= control_.size()) {
            return QVariant();
        }
        const RtControlRow &control = control_.at(row);
        if (index.column() == 0) {
            return control.CTRLSIGNALID;
        }
        if (index.column() == 1) {
            return control.CTRLSIGNALNAME;
        }
        if (index.column() == 2) {
            if (headerMode_ == PickerHeaderMode::Setpoint) {
                if (!control.hasSettingValue) {
                    return tr("无设定值");
                }
                return control.SETTINGVALUE;
            }
            if (headerMode_ == PickerHeaderMode::ControlShape) {
                return tr("合：%1　分：%2").arg(control.CLOSEDESCRIPTION, control.TRIPDESCRIPTION);
            }
            return QVariant();
        }
        if (index.column() == 3) {
            return control.EQUIPID;
        }
        break;
    }
    case PointTableKind::RtPower: {
        const int row = mappedRow(index.row());
        if (row < 0 || row >= power_.size()) {
            return QVariant();
        }
        const RtPowerRow &power = power_.at(row);
        if (index.column() == 0) {
            return power.YMSIGNALID;
        }
        if (index.column() == 1) {
            return power.YMSIGNALNAME;
        }
        if (index.column() == 2) {
            return power.POINTID;
        }
        if (index.column() == 3) {
            return power.EQUIPID;
        }
        break;
    }
    case PointTableKind::ArpSet: {
        const int row = mappedRow(index.row());
        if (row < 0 || row >= set_.size()) {
            return QVariant();
        }
        const ArpSetRow &setRow = set_.at(row);
        if (index.column() == 0) {
            return setRow.YSSIGNALID;
        }
        if (index.column() == 1) {
            return setRow.YSSIGNALNAME;
        }
        if (index.column() == 2) {
            return setRow.POINTID;
        }
        if (index.column() == 3) {
            return setRow.EQUIPID;
        }
        break;
    }
    case PointTableKind::NodeStatus:
    case PointTableKind::UnitStatus: {
        const StatusColumnRow *status = statusAt(index.row());
        if (status == 0) {
            return QVariant();
        }
        if (index.column() == 0) {
            return status->ownerName;
        }
        if (index.column() == 1) {
            return status->itemTitle;
        }
        if (index.column() == 2) {
            return netStateText(status->statusValue);
        }
        if (index.column() == 3) {
            return kind_ == PointTableKind::NodeStatus ? tr("节点") : tr("装置");
        }
        break;
    }
    case PointTableKind::SysInfo:
        if (index.row() != 0) {
            return QVariant();
        }
        if (index.column() == 0) {
            return tr("系统");
        }
        if (index.column() == 1) {
            return tr("远方就地闭锁");
        }
        if (index.column() == 2) {
            return lockStateText(remoteLocalLock_);
        }
        if (index.column() == 3) {
            return tr("系统信息");
        }
        break;
    }
    return QVariant();
}

QVariant PointPickerModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) {
        return QVariant();
    }
    if (headerMode_ == PickerHeaderMode::Status) {
        if (section == 0) {
            return tr("对象");
        }
        if (section == 1) {
            return tr("状态项");
        }
        if (section == 2) {
            return tr("当前值");
        }
        if (section == 3) {
            return tr("所属");
        }
        return QVariant();
    }
    if (section == 0) {
        return tr("信号号");
    }
    if (section == 1) {
        return tr("名称");
    }
    if (section == 2) {
        if (headerMode_ == PickerHeaderMode::AnalogDisplay) {
            return tr("实时值");
        }
        if (headerMode_ == PickerHeaderMode::ControlShape) {
            return tr("操作说明");
        }
        if (headerMode_ == PickerHeaderMode::Setpoint) {
            return tr("设定值");
        }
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
    case PointTableKind::RtAnalog: {
        const int source = mappedRow(row);
        if (source < 0 || source >= analog_.size()) {
            return false;
        }
        if (signalId != 0) {
            *signalId = analog_.at(source).YCSIGNALID;
        }
        if (signalName != 0) {
            *signalName = analog_.at(source).YCSIGNALNAME;
        }
        if (pointId != 0) {
            *pointId = analog_.at(source).POINTID;
        }
        return true;
    }
    case PointTableKind::RtDigital: {
        const int source = mappedRow(row);
        if (source < 0 || source >= digital_.size()) {
            return false;
        }
        if (signalId != 0) {
            *signalId = digital_.at(source).YXSIGNALID;
        }
        if (signalName != 0) {
            *signalName = digital_.at(source).YXSIGNALNAME;
        }
        if (pointId != 0) {
            *pointId = digital_.at(source).POINTID;
        }
        return true;
    }
    case PointTableKind::RtControl: {
        const int source = mappedRow(row);
        if (source < 0 || source >= control_.size()) {
            return false;
        }
        if (signalId != 0) {
            *signalId = control_.at(source).CTRLSIGNALID;
        }
        if (signalName != 0) {
            *signalName = control_.at(source).CTRLSIGNALNAME;
        }
        if (pointId != 0) {
            *pointId = 0;
        }
        return true;
    }
    case PointTableKind::RtPower: {
        const int source = mappedRow(row);
        if (source < 0 || source >= power_.size()) {
            return false;
        }
        if (signalId != 0) {
            *signalId = power_.at(source).YMSIGNALID;
        }
        if (signalName != 0) {
            *signalName = power_.at(source).YMSIGNALNAME;
        }
        if (pointId != 0) {
            *pointId = power_.at(source).POINTID;
        }
        return true;
    }
    case PointTableKind::ArpSet: {
        const int source = mappedRow(row);
        if (source < 0 || source >= set_.size()) {
            return false;
        }
        if (signalId != 0) {
            *signalId = set_.at(source).YSSIGNALID;
        }
        if (signalName != 0) {
            *signalName = set_.at(source).YSSIGNALNAME;
        }
        if (pointId != 0) {
            *pointId = set_.at(source).POINTID;
        }
        return true;
    }
    case PointTableKind::NodeStatus:
    case PointTableKind::UnitStatus: {
        const StatusColumnRow *status = statusAt(row);
        if (status == 0 || status->ownerId <= 0) {
            return false;
        }
        if (signalId != 0) {
            *signalId = status->ownerId;
        }
        if (signalName != 0) {
            *signalName = tr("%1 · %2").arg(status->ownerName, status->itemTitle);
        }
        if (pointId != 0) {
            *pointId = status->columnCode;
        }
        return true;
    }
    case PointTableKind::SysInfo:
        if (row != 0) {
            return false;
        }
        if (signalId != 0) {
            *signalId = 1;
        }
        if (signalName != 0) {
            *signalName = tr("远方就地闭锁（%1）").arg(lockStateText(remoteLocalLock_));
        }
        if (pointId != 0) {
            *pointId = kRemoteLocalLockCode;
        }
        return true;
    }
    return false;
}

bool PointPickerModel::fetchEquipMeta(int row, qint64 *equipId, qint64 *unitId, qint64 *unitModelId) const
{
    switch (kind_) {
    case PointTableKind::RtAnalog: {
        const int source = mappedRow(row);
        if (source < 0 || source >= analog_.size()) {
            return false;
        }
        if (equipId != 0) {
            *equipId = analog_.at(source).EQUIPID;
        }
        if (unitId != 0) {
            *unitId = analog_.at(source).UNITID;
        }
        if (unitModelId != 0) {
            *unitModelId = analog_.at(source).UNITMODELID;
        }
        return true;
    }
    case PointTableKind::RtDigital: {
        const int source = mappedRow(row);
        if (source < 0 || source >= digital_.size()) {
            return false;
        }
        if (equipId != 0) {
            *equipId = digital_.at(source).EQUIPID;
        }
        if (unitId != 0) {
            *unitId = digital_.at(source).UNITID;
        }
        if (unitModelId != 0) {
            *unitModelId = digital_.at(source).UNITMODELID;
        }
        return true;
    }
    case PointTableKind::RtControl: {
        const int source = mappedRow(row);
        if (source < 0 || source >= control_.size()) {
            return false;
        }
        if (equipId != 0) {
            *equipId = control_.at(source).EQUIPID;
        }
        if (unitId != 0) {
            *unitId = control_.at(source).UNITID;
        }
        if (unitModelId != 0) {
            *unitModelId = control_.at(source).UNITMODELID;
        }
        return true;
    }
    case PointTableKind::RtPower: {
        const int source = mappedRow(row);
        if (source < 0 || source >= power_.size()) {
            return false;
        }
        if (equipId != 0) {
            *equipId = power_.at(source).EQUIPID;
        }
        if (unitId != 0) {
            *unitId = power_.at(source).UNITID;
        }
        if (unitModelId != 0) {
            *unitModelId = power_.at(source).UNITMODELID;
        }
        return true;
    }
    case PointTableKind::ArpSet: {
        const int source = mappedRow(row);
        if (source < 0 || source >= set_.size()) {
            return false;
        }
        if (equipId != 0) {
            *equipId = set_.at(source).EQUIPID;
        }
        if (unitId != 0) {
            *unitId = set_.at(source).UNITID;
        }
        if (unitModelId != 0) {
            *unitModelId = set_.at(source).UNITMODELID;
        }
        return true;
    }
    case PointTableKind::NodeStatus:
    case PointTableKind::UnitStatus:
    case PointTableKind::SysInfo:
        if (equipId != 0) {
            *equipId = 0;
        }
        if (unitId != 0) {
            *unitId = 0;
        }
        if (unitModelId != 0) {
            *unitModelId = 0;
        }
        return true;
    }
    return false;
}

PointBindPanel::PointBindPanel(QWidget *parent)
    : QWidget(parent),
      document_(0),
      scene_(0),
      selectedGraId_(0),
      pickerModel_(new PointPickerModel(this)),
      tableKindCombo_(new QComboBox(this)),
      tableView_(new QTableView(this)),
      currentBindingLabel_(new QLabel(this)),
      hintLabel_(new QLabel(this)),
      applyButton_(new QPushButton(tr("绑定到图元"), this)),
      clearButton_(new QPushButton(tr("清除绑点"), this))
{
    addKindItem(tr("遥测"), PointTableKind::RtAnalog);
    addKindItem(tr("遥信"), PointTableKind::RtDigital);
    addKindItem(tr("遥控"), PointTableKind::RtControl);
    addKindItem(tr("遥脉"), PointTableKind::RtPower);
    addKindItem(tr("遥设"), PointTableKind::ArpSet);
    tableKindCombo_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    tableKindCombo_->setMinimumContentsLength(4);

    tableView_->setModel(pickerModel_);
    tableView_->horizontalHeader()->setStretchLastSection(true);
    tableView_->setMinimumHeight(120);
    tableView_->setMaximumHeight(160);
    tableView_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setSelectionMode(QAbstractItemView::SingleSelection);

    currentBindingLabel_->setWordWrap(true);
    hintLabel_->setWordWrap(true);
    hintLabel_->setVisible(false);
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
    layout->addWidget(hintLabel_);
    QVBoxLayout *buttons = new QVBoxLayout();
    buttons->addWidget(applyButton_);
    buttons->addWidget(clearButton_);
    layout->addLayout(buttons);
    setLayout(layout);

    connect(tableKindCombo_, SIGNAL(currentIndexChanged(int)), this, SLOT(onTableKindChanged(int)));
    connect(applyButton_, SIGNAL(clicked()), this, SLOT(onApplyBinding()));
    connect(clearButton_, SIGNAL(clicked()), this, SLOT(onClearBinding()));
    connect(tableView_->selectionModel(),
            SIGNAL(currentChanged(QModelIndex, QModelIndex)),
            this,
            SLOT(onPickerCurrentChanged(QModelIndex, QModelIndex)));
}

void PointBindPanel::addKindItem(const QString &text, PointTableKind kind)
{
    tableKindCombo_->addItem(text, static_cast<int>(kind));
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

void PointBindPanel::setSymbolBindContext(const QList<StatusColumnRow> &status, const SysInfoBindSnapshot &sysInfo)
{
    sysInfo_ = sysInfo;
    pickerModel_->setStatusRows(status);
    pickerModel_->setRemoteLocalLock(sysInfo.remoteLocalLock);
}

qint64 PointBindPanel::selectedGraId() const
{
    if (document_ == 0 || selectedElementId_.isEmpty()) {
        return 0;
    }
    const QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements.at(i).id == selectedElementId_) {
            return elements.at(i).graId;
        }
    }
    return 0;
}

void PointBindPanel::setSelectedElementId(const QString &elementId)
{
    selectedElementId_ = elementId;
    applySymbolMode();
    refreshBindingLabel();
}

void PointBindPanel::applySymbolMode()
{
    const PointTableKind previous = pickerModel_->tableKind();
    selectedGraId_ = selectedGraId();
    pickerModel_->setDigitalFilter(false, 0);
    pickerModel_->setSetpointOnly(false);
    pickerModel_->setHeaderMode(PickerHeaderMode::Point);
    baseHint_.clear();

    tableKindCombo_->blockSignals(true);
    tableKindCombo_->clear();
    if (selectedGraId_ == arp::symbols::SymbolKindRemoteLocal) {
        addKindItem(tr("遥信"), PointTableKind::RtDigital);
        addKindItem(tr("闭锁"), PointTableKind::SysInfo);
        pickerModel_->setDigitalFilter(true, sysInfo_.remoteLocalYxId);
        baseHint_ = tr("远方就地绑定系统遥信。闭锁：%1。").arg(lockStateText(sysInfo_.remoteLocalLock));
    } else if (selectedGraId_ == arp::symbols::SymbolKindNetStatus) {
        addKindItem(tr("节点状态"), PointTableKind::NodeStatus);
        addKindItem(tr("装置状态"), PointTableKind::UnitStatus);
        pickerModel_->setHeaderMode(PickerHeaderMode::Status);
        baseHint_ = tr("网络状态绑定节点或装置已有状态，取值断线或正常。");
    } else if (selectedGraId_ == arp::symbols::SymbolKindAnalogDisplay) {
        addKindItem(tr("遥测"), PointTableKind::RtAnalog);
        pickerModel_->setHeaderMode(PickerHeaderMode::AnalogDisplay);
        baseHint_ = tr("遥测显示绑定遥测号，并带出实时值、单位和品质码。");
    } else if (selectedGraId_ == arp::symbols::SymbolKindRemoteControl) {
        addKindItem(tr("遥控"), PointTableKind::RtControl);
        pickerModel_->setHeaderMode(PickerHeaderMode::ControlShape);
        baseHint_ = tr("只绑定遥控形状，不在画布执行。权限：遥控操作校验%1，遥控监护%2，允许操作%3，允许监护%4。")
                        .arg(enabledText(sysInfo_.ykOperCheck))
                        .arg(enabledText(sysInfo_.ykMon))
                        .arg(enabledText(sysInfo_.allowOper))
                        .arg(enabledText(sysInfo_.allowMon));
    } else if (selectedGraId_ == arp::symbols::SymbolKindSetpoint) {
        addKindItem(tr("遥控设定"), PointTableKind::RtControl);
        addKindItem(tr("遥设"), PointTableKind::ArpSet);
        pickerModel_->setSetpointOnly(true);
        pickerModel_->setHeaderMode(PickerHeaderMode::Setpoint);
        baseHint_ = tr("遥调绑定遥控设定值或遥设号，不在画布执行。权限：遥调操作校验%1，遥调监护%2，遥设操作校验%3，遥设监护%4。")
                        .arg(enabledText(sysInfo_.ytOperCheck))
                        .arg(enabledText(sysInfo_.ytMon))
                        .arg(enabledText(sysInfo_.ysOperCheck))
                        .arg(enabledText(sysInfo_.ysMon));
    } else {
        addKindItem(tr("遥测"), PointTableKind::RtAnalog);
        addKindItem(tr("遥信"), PointTableKind::RtDigital);
        addKindItem(tr("遥控"), PointTableKind::RtControl);
        addKindItem(tr("遥脉"), PointTableKind::RtPower);
        addKindItem(tr("遥设"), PointTableKind::ArpSet);
    }
    const int keep = tableKindCombo_->findData(static_cast<int>(previous));
    tableKindCombo_->setCurrentIndex(keep >= 0 ? keep : 0);
    tableKindCombo_->blockSignals(false);

    const QVariant data = tableKindCombo_->itemData(tableKindCombo_->currentIndex());
    const PointTableKind kind = data.isValid() ? static_cast<PointTableKind>(data.toInt()) : PointTableKind::RtAnalog;
    if (selectedGraId_ == arp::symbols::SymbolKindNetStatus || kind == PointTableKind::SysInfo || kind == PointTableKind::NodeStatus
        || kind == PointTableKind::UnitStatus) {
        pickerModel_->setHeaderMode(PickerHeaderMode::Status);
    } else if (selectedGraId_ == arp::symbols::SymbolKindSetpoint && kind == PointTableKind::ArpSet) {
        pickerModel_->setHeaderMode(PickerHeaderMode::Point);
    }
    pickerModel_->setTableKind(kind);
    refreshHint();
}

void PointBindPanel::refreshBindingLabel()
{
    if (document_ == 0 || selectedElementId_.isEmpty()) {
        currentBindingLabel_->setText(tr("未选择图元"));
        return;
    }
    const PointBinding *binding = document_->sceneData().bindingForElement(selectedElementId_);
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

void PointBindPanel::refreshHint()
{
    QString text = baseHint_;
    if (selectedGraId_ == arp::symbols::SymbolKindAnalogDisplay) {
        const QModelIndex current = tableView_->currentIndex();
        qint64 signalId = 0;
        qint64 pointId = 0;
        QString name;
        PointTableKind kind = PointTableKind::RtAnalog;
        if (current.isValid()
            && pickerModel_->fetchSelection(current.row(), &kind, &signalId, &name, &pointId)
            && kind == PointTableKind::RtAnalog) {
            const QString shown = pickerModel_->data(pickerModel_->index(current.row(), 2), Qt::DisplayRole).toString();
            text = tr("%1 当前遥测号 %2，%3。").arg(baseHint_).arg(signalId).arg(shown);
        }
    }
    hintLabel_->setText(text);
    hintLabel_->setVisible(!text.isEmpty());
}

void PointBindPanel::onTableKindChanged(int index)
{
    const QVariant data = tableKindCombo_->itemData(index);
    if (!data.isValid()) {
        return;
    }
    const PointTableKind kind = static_cast<PointTableKind>(data.toInt());
    if (selectedGraId_ == arp::symbols::SymbolKindNetStatus || kind == PointTableKind::SysInfo || kind == PointTableKind::NodeStatus
        || kind == PointTableKind::UnitStatus) {
        pickerModel_->setHeaderMode(PickerHeaderMode::Status);
    } else if (selectedGraId_ == arp::symbols::SymbolKindAnalogDisplay) {
        pickerModel_->setHeaderMode(PickerHeaderMode::AnalogDisplay);
    } else if (selectedGraId_ == arp::symbols::SymbolKindRemoteControl) {
        pickerModel_->setHeaderMode(PickerHeaderMode::ControlShape);
    } else if (selectedGraId_ == arp::symbols::SymbolKindSetpoint && kind == PointTableKind::RtControl) {
        pickerModel_->setHeaderMode(PickerHeaderMode::Setpoint);
        pickerModel_->setSetpointOnly(true);
    } else if (selectedGraId_ == arp::symbols::SymbolKindSetpoint && kind == PointTableKind::ArpSet) {
        pickerModel_->setHeaderMode(PickerHeaderMode::Point);
        pickerModel_->setSetpointOnly(false);
    } else {
        pickerModel_->setHeaderMode(PickerHeaderMode::Point);
        pickerModel_->setSetpointOnly(false);
    }
    pickerModel_->setTableKind(kind);
    refreshHint();
}

void PointBindPanel::onPickerCurrentChanged(const QModelIndex &current, const QModelIndex &previous)
{
    (void)current;
    (void)previous;
    refreshHint();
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

    QList<CanvasElement> &elements = document_->sceneData().elements();
    for (int i = 0; i < elements.size(); ++i) {
        if (elements[i].id == selectedElementId_) {
            if (kind == PointTableKind::NodeStatus || kind == PointTableKind::UnitStatus
                || kind == PointTableKind::SysInfo) {
                elements[i].equipId = 0;
            } else {
                elements[i].equipId = binding.equipId;
            }
            break;
        }
    }
    refreshBindingLabel();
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
    refreshBindingLabel();
    if (scene_ != 0) {
        scene_->rebuildFromDocument();
    }
    emit bindingApplied(selectedElementId_);
}

} // namespace canvas
} // namespace arp
