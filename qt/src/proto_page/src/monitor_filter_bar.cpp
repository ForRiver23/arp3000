#include "arp/proto_page/monitor_filter_bar.h"

#include "arp/proto_page/proto_page_ui.h"

#include <QComboBox>
#include <QFontMetrics>
#include <QGridLayout>
#include <QLabel>
#include <QSizePolicy>

namespace arp {
namespace proto_page {
namespace {

QLabel* makeFilterLabel(QWidget* parent, const QString& text) {
    QLabel* label = new QLabel(text, parent);
    label->setObjectName(QLatin1String("MonitorFilterLabel"));
    label->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
    return label;
}

#if defined(ARP_PROTO_PAGE_USE_PROTO_DEBUG)
const int kMonitorModuleCount = proto_debug::kModuleCount;
#else
const int kMonitorModuleCount = kModuleCount;
#endif

}  // namespace

MonitorFilterBar::MonitorFilterBar(QWidget* parent)
    : QWidget(parent),
      layout_(new QGridLayout(this)),
      direction_combo_(new QComboBox(this)),
      module_combo_(new QComboBox(this)),
      bound_net_combo_(new QComboBox(this)),
      card1_status_combo_(new QComboBox(this)),
      card2_status_combo_(new QComboBox(this)),
      double_net_combo_(new QComboBox(this)) {
    setObjectName(QLatin1String("MonitorFilterBar"));

    direction_combo_->setObjectName(QLatin1String("DirectionFilterCombo"));
    module_combo_->setObjectName(QLatin1String("ModuleFilterCombo"));
    bound_net_combo_->setObjectName(QLatin1String("BoundNetFilterCombo"));
    card1_status_combo_->setObjectName(QLatin1String("Card1StatusFilterCombo"));
    card2_status_combo_->setObjectName(QLatin1String("Card2StatusFilterCombo"));
    double_net_combo_->setObjectName(QLatin1String("DoubleNetFilterCombo"));

    populateDirection();
    populateModule();
    populateBoundNet();
    populateStatusValues(card1_status_combo_);
    populateStatusValues(card2_status_combo_);
    populateDoubleNet();

    tuneCombo(direction_combo_);
    tuneCombo(module_combo_);
    tuneCombo(bound_net_combo_);
    tuneCombo(card1_status_combo_);
    tuneCombo(card2_status_combo_);
    tuneCombo(double_net_combo_);

    QLabel* direction_label = makeFilterLabel(this, tr("方向"));
    QLabel* module_label = makeFilterLabel(this, tr("模块"));
    QLabel* bound_label = makeFilterLabel(this, tr("端口绑定"));
    QLabel* card1_label = makeFilterLabel(this, tr("甲网通道"));
    QLabel* card2_label = makeFilterLabel(this, tr("乙网通道"));
    QLabel* double_label = makeFilterLabel(this, tr("双网"));

    tuneLabel(direction_label, tr("方向"));
    tuneLabel(module_label, tr("模块"));
    tuneLabel(bound_label, tr("端口绑定"));
    tuneLabel(card1_label, tr("甲网通道"));
    tuneLabel(card2_label, tr("乙网通道"));
    tuneLabel(double_label, tr("双网"));

    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    const QFontMetrics barMetrics(font());
    const int rowMin = barMetrics.lineSpacing() + 40;
    layout_->setContentsMargins(16, 16, 16, 14);
    layout_->setHorizontalSpacing(12);
    layout_->setVerticalSpacing(12);
    layout_->setRowMinimumHeight(0, rowMin);
    layout_->setRowMinimumHeight(1, rowMin);
    layout_->addWidget(direction_label, 0, 0);
    layout_->addWidget(direction_combo_, 0, 1);
    layout_->addWidget(module_label, 0, 2);
    layout_->addWidget(module_combo_, 0, 3);

    layout_->addWidget(bound_label, 1, 0);
    layout_->addWidget(bound_net_combo_, 1, 1);
    layout_->addWidget(card1_label, 1, 2);
    layout_->addWidget(card1_status_combo_, 1, 3);
    layout_->addWidget(card2_label, 1, 4);
    layout_->addWidget(card2_status_combo_, 1, 5);
    layout_->addWidget(double_label, 1, 6);
    layout_->addWidget(double_net_combo_, 1, 7);

    const int comboColumn = direction_combo_->minimumWidth();
    layout_->setColumnMinimumWidth(1, comboColumn);
    layout_->setColumnMinimumWidth(3, comboColumn);
    layout_->setColumnMinimumWidth(5, comboColumn);
    layout_->setColumnMinimumWidth(7, comboColumn);
    layout_->setColumnStretch(1, 1);
    layout_->setColumnStretch(3, 1);
    layout_->setColumnStretch(5, 1);
    layout_->setColumnStretch(7, 1);

    connect(direction_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(module_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(bound_net_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(card1_status_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(card2_status_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
    connect(double_net_combo_, SIGNAL(currentIndexChanged(int)), this, SLOT(emitCurrentFilter()));
}

MonitorViewFilter MonitorFilterBar::filter() const {
    MonitorViewFilter result;
    result.direction = direction_combo_->currentData().toInt();
    result.module = module_combo_->currentData().toInt();
    result.boundNet = bound_net_combo_->currentData().toLongLong();
    result.card1Status = card1_status_combo_->currentData().toLongLong();
    result.card2Status = card2_status_combo_->currentData().toLongLong();
    result.doubleNet = double_net_combo_->currentData().toLongLong();
    return result;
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
    for (int i = 0; i < kMonitorModuleCount; ++i) {
        const MonitorModule module = static_cast<MonitorModule>(i);
        module_combo_->addItem(ProtoPageUi::moduleText(module), QVariant(i));
    }
}

void MonitorFilterBar::populateBoundNet() {
    addAnyItem(bound_net_combo_);
    bound_net_combo_->addItem(tr("甲网"), QVariant(static_cast<qlonglong>(1)));
    bound_net_combo_->addItem(tr("乙网"), QVariant(static_cast<qlonglong>(2)));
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

void MonitorFilterBar::tuneCombo(QComboBox* combo) {
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(14);
    combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    const QFontMetrics metrics(combo->font());
    int textWidth = metrics.horizontalAdvance(QLatin1String("Not reported"));
    const int moduleWidth = metrics.horizontalAdvance(tr("五防钥匙通讯"));
    if (moduleWidth > textWidth) {
        textWidth = moduleWidth;
    }
    combo->setMinimumWidth(textWidth + metrics.averageCharWidth() * 4 + 32);
}

void MonitorFilterBar::tuneLabel(QLabel* label, const QString& sampleText) {
    QFont bold = label->font();
    bold.setBold(true);
    label->setFont(bold);
    const QFontMetrics metrics(bold);
    label->setMinimumWidth(metrics.horizontalAdvance(sampleText) + metrics.averageCharWidth());
    label->setMinimumHeight(metrics.lineSpacing() + 8);
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    label->setContentsMargins(0, 4, 0, 4);
    label->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Preferred);
}

}  // namespace proto_page
}  // namespace arp
