#include "arp/proto_page/monitor_filter_bar.h"

#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/metrics.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>

namespace arp {
namespace proto_page {

MonitorFilterBar::MonitorFilterBar(QWidget* parent)
    : QWidget(parent),
      layout_(new QHBoxLayout(this)),
      direction_combo_(new QComboBox(this)),
      module_combo_(new QComboBox(this)),
      port_combo_(new QComboBox(this)),
      bound_net_combo_(new QComboBox(this)),
      card1_status_combo_(new QComboBox(this)),
      card2_status_combo_(new QComboBox(this)),
      double_net_combo_(new QComboBox(this)) {
    setObjectName(QLatin1String("MonitorFilterBar"));

    direction_combo_->setObjectName(QLatin1String("DirectionFilterCombo"));
    module_combo_->setObjectName(QLatin1String("ModuleFilterCombo"));
    port_combo_->setObjectName(QLatin1String("PortFilterCombo"));
    bound_net_combo_->setObjectName(QLatin1String("BoundNetFilterCombo"));
    card1_status_combo_->setObjectName(QLatin1String("Card1StatusFilterCombo"));
    card2_status_combo_->setObjectName(QLatin1String("Card2StatusFilterCombo"));
    double_net_combo_->setObjectName(QLatin1String("DoubleNetFilterCombo"));

    populateDirection();
    populateModule();
    addAnyItem(port_combo_);
    populateBoundNet();
    populateStatusValues(card1_status_combo_);
    populateStatusValues(card2_status_combo_);
    populateDoubleNet();

    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(ui::Metrics::gap());
    addFilter(tr("方向"), direction_combo_);
    addFilter(tr("模块"), module_combo_);
    addFilter(tr("端口"), port_combo_);
    addFilter(tr("端口绑定"), bound_net_combo_);
    addFilter(tr("A网通道"), card1_status_combo_);
    addFilter(tr("B网通道"), card2_status_combo_);
    addFilter(tr("A/B网"), double_net_combo_);

    connect(direction_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(module_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(port_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(bound_net_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(card1_status_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(card2_status_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(double_net_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
}

MonitorViewFilter MonitorFilterBar::filter() const {
    MonitorViewFilter result;
    result.direction = direction_combo_->currentData().toInt();
    result.module = module_combo_->currentData().toInt();
    result.portId = port_combo_->currentData().toLongLong();
    result.boundNet = bound_net_combo_->currentData().toLongLong();
    result.card1Status = card1_status_combo_->currentData().toLongLong();
    result.card2Status = card2_status_combo_->currentData().toLongLong();
    result.doubleNet = double_net_combo_->currentData().toLongLong();
    return result;
}

void MonitorFilterBar::addPorts(const QVector<qint64>& portIds) {
    const QSignalBlocker blocker(port_combo_);
    for (int i = 0; i < portIds.size(); ++i) {
        const qint64 portId = portIds.at(i);
        if (portId < 0 || port_combo_->findData(QVariant(portId)) >= 0) {
            continue;
        }
        int row = 1;
        while (row < port_combo_->count() && port_combo_->itemData(row).toLongLong() < portId) {
            ++row;
        }
        port_combo_->insertItem(row, ProtoPageUi::portText(portId), QVariant(portId));
    }
}

void MonitorFilterBar::emitCurrentFilter() {
    emit filterChanged();
}

void MonitorFilterBar::addAnyItem(QComboBox* combo) {
    combo->addItem(tr("全部"), QVariant(kViewFilterAny));
}

void MonitorFilterBar::addNotReportedItem(QComboBox* combo) {
    combo->addItem(tr("未上报"), QVariant(static_cast<qlonglong>(kViewFilterNotReported)));
}

void MonitorFilterBar::populateDirection() {
    addAnyItem(direction_combo_);
    direction_combo_->addItem(ProtoPageUi::directionText(kDirReceive),
                            QVariant(static_cast<int>(kDirReceive)));
    direction_combo_->addItem(ProtoPageUi::directionText(kDirSend),
                            QVariant(static_cast<int>(kDirSend)));
}

void MonitorFilterBar::populateModule() {
    addAnyItem(module_combo_);
    for (int i = 0; i < kModuleCount; ++i) {
        const MonitorModule module = static_cast<MonitorModule>(i);
        module_combo_->addItem(ProtoPageUi::moduleText(module), QVariant(i));
    }
}

void MonitorFilterBar::populateBoundNet() {
    addAnyItem(bound_net_combo_);
    bound_net_combo_->addItem(ProtoPageUi::netName(1), QVariant(static_cast<qlonglong>(1)));
    bound_net_combo_->addItem(ProtoPageUi::netName(2), QVariant(static_cast<qlonglong>(2)));
}

void MonitorFilterBar::populateStatusValues(QComboBox* combo) {
    addAnyItem(combo);
    addNotReportedItem(combo);
    combo->addItem(QLatin1String("0"), QVariant(static_cast<qlonglong>(0)));
    combo->addItem(QLatin1String("1"), QVariant(static_cast<qlonglong>(1)));
    combo->addItem(QLatin1String("2"), QVariant(static_cast<qlonglong>(2)));
}

void MonitorFilterBar::populateDoubleNet() {
    addAnyItem(double_net_combo_);
    addNotReportedItem(double_net_combo_);
    double_net_combo_->addItem(tr("关"), QVariant(static_cast<qlonglong>(0)));
    double_net_combo_->addItem(tr("开"), QVariant(static_cast<qlonglong>(1)));
}

// 一组「标题 下拉框」；组与组之间多空一点，看得出哪个标题管哪个框。下拉框按最长的选项定宽。
void MonitorFilterBar::addFilter(const QString& text, QComboBox* combo) {
    if (layout_->count() > 0) {
        layout_->addSpacing(ui::Metrics::gap() * 3);
    }
    QLabel* label = new QLabel(text, this);
    label->setObjectName(QLatin1String("MonitorFilterLabel"));
    label->setBuddy(combo);
    combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    layout_->addWidget(label);
    layout_->addWidget(combo);
}

}  // namespace proto_page
}  // namespace arp
