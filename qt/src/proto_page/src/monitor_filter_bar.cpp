#include "arp/proto_page/monitor_filter_bar.h"

#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/metrics.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPair>
#include <QSettings>
#include <QToolButton>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {
namespace {

const char kSettingsGroup[] = "protoMonitor/filter";

QVariant longValue(qint64 value) { return QVariant(static_cast<qlonglong>(value)); }

void selectData(QComboBox *combo, const QVariant &value) {
    const int index = combo->findData(value);
    combo->setCurrentIndex(index < 0 ? 0 : index);
}

}  // namespace

MonitorFilterBar::MonitorFilterBar(QWidget *parent)
    : QWidget(parent), m_settings(nullptr), m_restoring(false) {
    setObjectName(QStringLiteral("MonitorFilterBar"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *rows = new QVBoxLayout(this);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(gap);
    QWidget *firstRow = new QWidget(this);
    QHBoxLayout *first = new QHBoxLayout(firstRow);
    first->setContentsMargins(0, 0, 0, 0);
    first->setSpacing(gap);

    m_direction = addCombo(first, tr("方向"), "DirectionFilterCombo");
    m_direction->addItem(tr("全部"), QVariant(kViewFilterAny));
    m_direction->addItem(ProtoPageUi::directionText(kDirReceive), QVariant(int(kDirReceive)));
    m_direction->addItem(ProtoPageUi::directionText(kDirSend), QVariant(int(kDirSend)));

    first->addSpacing(gap * 2);
    QLabel *categoryLabel = new QLabel(tr("类别"), firstRow);
    m_category = new QToolButton(firstRow);
    m_category->setObjectName(QStringLiteral("CategoryFilterButton"));
    m_category->setPopupMode(QToolButton::InstantPopup);
    QMenu *menu = new QMenu(m_category);
    QAction *all = menu->addAction(tr("全部类别"));
    menu->addSeparator();
    for (int i = 0; i < proto_debug::kCatCount; ++i) {
        QAction *action = menu->addAction(ProtoPageUi::categoryText(MessageCategory(i)));
        action->setCheckable(true);
        action->setChecked(true);
        m_categoryActions << action;
        connect(action, &QAction::toggled, this, [this]() {
            refreshCategoryText();
            onChanged();
        });
    }
    connect(all, &QAction::triggered, this, [this]() {
        m_restoring = true;
        for (int i = 0; i < m_categoryActions.size(); ++i) {
            m_categoryActions.at(i)->setChecked(true);
        }
        m_restoring = false;
        refreshCategoryText();
        onChanged();
    });
    m_category->setMenu(menu);
    first->addWidget(categoryLabel);
    first->addWidget(m_category);

    first->addSpacing(gap * 2);
    m_module = addCombo(first, tr("模块"), "ModuleFilterCombo");
    m_module->addItem(tr("全部"), QVariant(kViewFilterAny));
    for (int i = 0; i < kModuleCount; ++i) {
        m_module->addItem(ProtoPageUi::moduleText(MonitorModule(i)), QVariant(i));
    }
    first->addSpacing(gap * 2);
    m_net = addCombo(first, tr("网"), "NetFilterCombo");
    m_net->addItem(tr("全部"), longValue(kViewFilterAny));
    m_net->addItem(ProtoPageUi::netName(1), longValue(1));
    m_net->addItem(ProtoPageUi::netName(2), longValue(2));
    first->addSpacing(gap * 2);
    m_onlyErrors = new QCheckBox(tr("只看解析失败"), firstRow);
    m_onlyErrors->setObjectName(QStringLiteral("OnlyErrorsCheck"));
    first->addWidget(m_onlyErrors);
    first->addSpacing(gap * 2);
    m_more = new QToolButton(firstRow);
    m_more->setObjectName(QStringLiteral("MoreFilterButton"));
    m_more->setText(tr("更多条件"));
    m_more->setCheckable(true);
    m_more->setArrowType(Qt::DownArrow);
    m_more->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    first->addWidget(m_more);
    first->addStretch(1);
    rows->addWidget(firstRow);

    m_moreRow = new QWidget(this);
    m_moreRow->setObjectName(QStringLiteral("MoreFilterRow"));
    QHBoxLayout *second = new QHBoxLayout(m_moreRow);
    second->setContentsMargins(0, 0, 0, 0);
    second->setSpacing(gap);
    m_card1 = addCombo(second, tr("A网通道"), "Card1StatusFilterCombo");
    fillStatusValues(m_card1, ProtoPageUi::channelStateText(0), ProtoPageUi::channelStateText(1));
    second->addSpacing(gap * 2);
    m_card2 = addCombo(second, tr("B网通道"), "Card2StatusFilterCombo");
    fillStatusValues(m_card2, ProtoPageUi::channelStateText(0), ProtoPageUi::channelStateText(1));
    second->addSpacing(gap * 2);
    m_doubleNet = addCombo(second, tr("A/B网"), "DoubleNetFilterCombo");
    fillStatusValues(m_doubleNet, ProtoPageUi::doubleNetText(0), ProtoPageUi::doubleNetText(1));
    second->addSpacing(gap * 2);
    m_abFlag = addCombo(second, tr("主备标志"), "AbFlagFilterCombo");
    fillStatusValues(m_abFlag, ProtoPageUi::abFlagText(0), ProtoPageUi::abFlagText(1));
    second->addSpacing(gap * 2);
    m_ifOpened = addCombo(second, tr("端口打开"), "IfOpenedFilterCombo");
    fillStatusValues(m_ifOpened, ProtoPageUi::portOpenedText(0), ProtoPageUi::portOpenedText(1));
    second->addStretch(1);
    rows->addWidget(m_moreRow);
    m_moreRow->setVisible(false);
    refreshCategoryText();

    const QList<QComboBox *> combos = QList<QComboBox *>()
                                      << m_direction << m_module << m_net << m_card1 << m_card2
                                      << m_doubleNet << m_abFlag << m_ifOpened;
    for (int i = 0; i < combos.size(); ++i) {
        connect(combos.at(i),
                static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                &MonitorFilterBar::onChanged);
    }
    connect(m_onlyErrors, &QCheckBox::toggled, this, &MonitorFilterBar::onChanged);
    connect(m_more, &QToolButton::toggled, this, [this](bool shown) {
        setMoreShown(shown);
        save();
    });
}

QComboBox *MonitorFilterBar::addCombo(QHBoxLayout *row, const QString &text, const char *name) {
    QLabel *label = new QLabel(text, row->parentWidget());
    QComboBox *combo = new QComboBox(row->parentWidget());
    combo->setObjectName(QLatin1String(name));
    combo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    label->setBuddy(combo);
    row->addWidget(label);
    row->addWidget(combo);
    return combo;
}

/* 双网各项的选项：全部、未上报，再按 0、1 两个约定的取值写成文字（存的仍是原值）。 */
void MonitorFilterBar::fillStatusValues(QComboBox *combo, const QString &zero, const QString &one) {
    combo->addItem(tr("全部"), longValue(kViewFilterAny));
    combo->addItem(tr("未上报"), longValue(kViewFilterNotReported));
    combo->addItem(zero, longValue(0));
    combo->addItem(one, longValue(1));
}

MonitorViewFilter MonitorFilterBar::filter() const {
    MonitorViewFilter result;
    result.direction = m_direction->currentData().toInt();
    result.module = m_module->currentData().toInt();
    result.categories = 0;
    for (int i = 0; i < m_categoryActions.size(); ++i) {
        if (m_categoryActions.at(i)->isChecked()) {
            result.categories |= 1u << i;
        }
    }
    result.onlyErrors = m_onlyErrors->isChecked();
    result.boundNet = m_net->currentData().toLongLong();
    result.card1Status = m_card1->currentData().toLongLong();
    result.card2Status = m_card2->currentData().toLongLong();
    result.doubleNet = m_doubleNet->currentData().toLongLong();
    result.abFlag = m_abFlag->currentData().toLongLong();
    result.ifOpened = m_ifOpened->currentData().toLongLong();
    return result;
}

void MonitorFilterBar::setCategoryChecked(MessageCategory category, bool checked) {
    const int index = static_cast<int>(category);
    if (index >= 0 && index < m_categoryActions.size()) {
        m_categoryActions.at(index)->setChecked(checked);
    }
}

void MonitorFilterBar::setMoreShown(bool shown) {
    m_moreRow->setVisible(shown);
    m_more->setChecked(shown);
    m_more->setArrowType(shown ? Qt::UpArrow : Qt::DownArrow);
}

bool MonitorFilterBar::moreShown() const { return m_more->isChecked(); }

/* 类别按钮的字：全选写「全部」，选一类写类名，否则写选了几类。 */
void MonitorFilterBar::refreshCategoryText() {
    int checked = 0;
    QString only;
    for (int i = 0; i < m_categoryActions.size(); ++i) {
        if (m_categoryActions.at(i)->isChecked()) {
            ++checked;
            only = m_categoryActions.at(i)->text();
        }
    }
    if (checked == m_categoryActions.size()) {
        m_category->setText(tr("全部"));
    } else if (checked == 1) {
        m_category->setText(only);
    } else {
        m_category->setText(tr("%1 类").arg(checked));
    }
}

void MonitorFilterBar::onChanged() {
    if (m_restoring) {
        return;
    }
    save();
    emit filterChanged();
}

void MonitorFilterBar::setSettings(QSettings *settings) {
    m_settings = settings;
    restore();
}

void MonitorFilterBar::save() const {
    if (m_settings == nullptr || m_restoring) {
        return;
    }
    const MonitorViewFilter current = filter();
    m_settings->beginGroup(QLatin1String(kSettingsGroup));
    m_settings->setValue(QStringLiteral("direction"), current.direction);
    m_settings->setValue(QStringLiteral("module"), current.module);
    m_settings->setValue(QStringLiteral("categories"), current.categories);
    m_settings->setValue(QStringLiteral("onlyErrors"), current.onlyErrors);
    m_settings->setValue(QStringLiteral("net"), static_cast<qlonglong>(current.boundNet));
    m_settings->setValue(QStringLiteral("card1"), static_cast<qlonglong>(current.card1Status));
    m_settings->setValue(QStringLiteral("card2"), static_cast<qlonglong>(current.card2Status));
    m_settings->setValue(QStringLiteral("doubleNet"), static_cast<qlonglong>(current.doubleNet));
    m_settings->setValue(QStringLiteral("abFlag"), static_cast<qlonglong>(current.abFlag));
    m_settings->setValue(QStringLiteral("ifOpened"), static_cast<qlonglong>(current.ifOpened));
    m_settings->setValue(QStringLiteral("more"), moreShown());
    m_settings->endGroup();
}

void MonitorFilterBar::restore() {
    if (m_settings == nullptr) {
        return;
    }
    m_restoring = true;
    m_settings->beginGroup(QLatin1String(kSettingsGroup));
    selectData(m_direction, QVariant(m_settings->value(QStringLiteral("direction"), -1).toInt()));
    selectData(m_module, QVariant(m_settings->value(QStringLiteral("module"), -1).toInt()));
    const quint32 categories =
        m_settings->value(QStringLiteral("categories"), MonitorViewFilter::allCategories())
            .toUInt();
    for (int i = 0; i < m_categoryActions.size(); ++i) {
        m_categoryActions.at(i)->setChecked((categories & (1u << i)) != 0);
    }
    m_onlyErrors->setChecked(m_settings->value(QStringLiteral("onlyErrors"), false).toBool());
    const QList<QPair<QComboBox *, QString> > statusCombos =
        QList<QPair<QComboBox *, QString> >()
        << qMakePair(m_net, QStringLiteral("net")) << qMakePair(m_card1, QStringLiteral("card1"))
        << qMakePair(m_card2, QStringLiteral("card2"))
        << qMakePair(m_doubleNet, QStringLiteral("doubleNet"))
        << qMakePair(m_abFlag, QStringLiteral("abFlag"))
        << qMakePair(m_ifOpened, QStringLiteral("ifOpened"));
    for (int i = 0; i < statusCombos.size(); ++i) {
        const qlonglong value = m_settings->value(statusCombos.at(i).second, -1).toLongLong();
        selectData(statusCombos.at(i).first, QVariant(value));
    }
    const bool more = m_settings->value(QStringLiteral("more"), false).toBool();
    m_settings->endGroup();
    setMoreShown(more);
    refreshCategoryText();
    m_restoring = false;
}

}  // namespace proto_page
}  // namespace arp
