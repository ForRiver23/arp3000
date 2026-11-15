#include "signal_picker_dialog.h"

#include "arp/hisstore/registration_list.h"
#include "arp/hisstore/store_units.h"
#include "arp/report/report_cell.h"
#include "arp/report/report_constants.h"
#include "arp/ui/metrics.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace arp {
namespace report {

namespace {

const int kIndexRole = Qt::UserRole + 1;
// 缺省的小数位与库里一致（小数位为空时取 1）。
const int kDefaultDecimals = 1;

/* 分组节点（厂站、间隔、设备）：只能展开，不能勾。 */
QTreeWidgetItem *groupItem(QTreeWidget *tree, QTreeWidgetItem *parent, const QString &name) {
    QTreeWidgetItem *item =
        parent == nullptr ? new QTreeWidgetItem(tree) : new QTreeWidgetItem(parent);
    item->setText(0, name);
    item->setFlags(Qt::ItemIsEnabled);
    return item;
}

QString pointText(const HTDAYSTORE &item) {
    const QString mode = item.STOREMODE == hisstore::kStoreSecond ? SignalPickerDialog::tr("秒级")
                                                                  : SignalPickerDialog::tr("分钟");
    const QString name =
        item.SIGNAME.isEmpty() ? SignalPickerDialog::tr("登记 %1").arg(item.ID) : item.SIGNAME;
    return SignalPickerDialog::tr("%1（%2）").arg(name, mode);
}

}  // namespace

SignalPickerDialog::SignalPickerDialog(const QList<HTDAYSTORE> &registrations, QWidget *parent)
    : QDialog(parent), m_registrations(registrations), m_updating(false) {
    setObjectName(QStringLiteral("report.signalPicker"));
    setWindowTitle(tr("选信号"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setSpacing(gap * 2);

    QHBoxLayout *filterRow = new QHBoxLayout;
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(QStringLiteral("picker.filter"));
    m_filter->setPlaceholderText(tr("搜索名称、厂站、间隔或设备"));
    m_filter->setClearButtonEnabled(true);
    filterRow->addWidget(m_filter, 1);
    m_kind = new QButtonGroup(this);
    QRadioButton *analog = new QRadioButton(tr("遥测"), this);
    QRadioButton *power = new QRadioButton(tr("遥脉"), this);
    analog->setChecked(true);
    m_kind->addButton(analog, kSigTypeAnalog);
    m_kind->addButton(power, kSigTypePower);
    m_mode = new QButtonGroup(this);
    QRadioButton *minute = new QRadioButton(tr("分钟"), this);
    QRadioButton *second = new QRadioButton(tr("秒级"), this);
    minute->setChecked(true);
    m_mode->addButton(minute, hisstore::kStoreMinute);
    m_mode->addButton(second, hisstore::kStoreSecond);
    filterRow->addSpacing(gap * 2);
    filterRow->addWidget(analog);
    filterRow->addWidget(power);
    filterRow->addSpacing(gap * 2);
    filterRow->addWidget(minute);
    filterRow->addWidget(second);
    layout->addLayout(filterRow);

    QSplitter *split = new QSplitter(Qt::Horizontal, this);
    m_tree = new QTreeWidget(split);
    m_tree->setObjectName(QStringLiteral("picker.tree"));
    m_tree->setHeaderHidden(true);
    QWidget *right = new QWidget(split);
    QVBoxLayout *rightLayout = new QVBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->addWidget(new QLabel(tr("已选（按铺的顺序）"), right));
    m_list = new QListWidget(right);
    m_list->setObjectName(QStringLiteral("picker.chosen"));
    rightLayout->addWidget(m_list, 1);
    QHBoxLayout *moveRow = new QHBoxLayout;
    QPushButton *up = new QPushButton(tr("上移"), right);
    QPushButton *down = new QPushButton(tr("下移"), right);
    moveRow->addStretch(1);
    moveRow->addWidget(up);
    moveRow->addWidget(down);
    rightLayout->addLayout(moveRow);
    split->addWidget(m_tree);
    split->addWidget(right);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    layout->addWidget(split, 1);

    QHBoxLayout *valueRow = new QHBoxLayout;
    m_valueType = new QComboBox(this);
    m_valueType->setObjectName(QStringLiteral("picker.valueType"));
    const int types[] = {kValueTypeRealtime, kValueTypeMax, kValueTypeMin,
                         kValueTypeAvg,      kValueTypeSum, kValueTypeCurvePoint};
    for (int i = 0; i < 6; ++i) {
        m_valueType->addItem(valueTypeTitle(types[i]), types[i]);
    }
    m_decimals = new QSpinBox(this);
    m_decimals->setObjectName(QStringLiteral("picker.decimals"));
    m_decimals->setRange(0, 10);
    m_decimals->setValue(kDefaultDecimals);
    valueRow->addWidget(new QLabel(tr("取值"), this));
    valueRow->addWidget(m_valueType);
    valueRow->addSpacing(gap * 2);
    valueRow->addWidget(new QLabel(tr("小数位"), this));
    valueRow->addWidget(m_decimals);
    valueRow->addStretch(1);
    QDialogButtonBox *buttons =
        new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("确定"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("取消"));
    valueRow->addWidget(buttons);
    layout->addLayout(valueRow);

    buildTree();
    applyFilter();
    connect(m_filter, &QLineEdit::textChanged, this, [this]() { applyFilter(); });
    const auto filterOnClick =
        static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked);
    connect(m_kind, filterOnClick, this, [this]() { applyFilter(); });
    connect(m_mode, filterOnClick, this, [this]() { applyFilter(); });
    connect(m_tree, &QTreeWidget::itemChanged, this,
            [this](QTreeWidgetItem *item) { onItemChanged(item); });
    connect(up, &QPushButton::clicked, this, [this]() { moveSelected(m_list->currentRow(), -1); });
    connect(down, &QPushButton::clicked, this,
            [this]() { moveSelected(m_list->currentRow(), 1); });
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    const QFontMetrics metrics(font());
    resize(metrics.averageCharWidth() * 100, metrics.height() * 30);
}

/* 树按登记自己的厂站、间隔、设备名分组（hisstore 共用登记清单的树）；名称为空的放在「（未分组）」下。 */
void SignalPickerDialog::buildTree() {
    m_updating = true;
    const QString none = tr("（未分组）");
    hisstore::RegistrationList list;
    list.setRegistrations(m_registrations);
    const QList<hisstore::SiteGroup> sites = list.tree();
    for (int s = 0; s < sites.size(); ++s) {
        const hisstore::SiteGroup &siteGroup = sites.at(s);
        QTreeWidgetItem *site =
            groupItem(m_tree, nullptr, siteGroup.SITENAME.isEmpty() ? none : siteGroup.SITENAME);
        for (int b = 0; b < siteGroup.bays.size(); ++b) {
            const hisstore::BayGroup &bayGroup = siteGroup.bays.at(b);
            QTreeWidgetItem *bay =
                groupItem(m_tree, site, bayGroup.BAYNAME.isEmpty() ? none : bayGroup.BAYNAME);
            for (int e = 0; e < bayGroup.equipments.size(); ++e) {
                const hisstore::EquipGroup &equipGroup = bayGroup.equipments.at(e);
                QTreeWidgetItem *equip = groupItem(
                    m_tree, bay, equipGroup.EQUIPNAME.isEmpty() ? none : equipGroup.EQUIPNAME);
                for (int p = 0; p < equipGroup.points.size(); ++p) {
                    const int index = equipGroup.points.at(p);
                    QTreeWidgetItem *point = new QTreeWidgetItem(equip);
                    point->setText(0, pointText(m_registrations.at(index)));
                    point->setData(0, kIndexRole, index);
                    point->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable |
                                    Qt::ItemIsSelectable);
                    point->setCheckState(0, Qt::Unchecked);
                }
            }
        }
    }
    m_tree->expandAll();
    m_updating = false;
}

/* 过滤：类型、粒度要相符，搜索字在点名或它的厂站、间隔、设备名里。没有点的分组藏起来。 */
void SignalPickerDialog::applyFilter() {
    const QString text = m_filter->text().trimmed();
    for (int s = 0; s < m_tree->topLevelItemCount(); ++s) {
        QTreeWidgetItem *site = m_tree->topLevelItem(s);
        bool siteShown = false;
        for (int b = 0; b < site->childCount(); ++b) {
            QTreeWidgetItem *bay = site->child(b);
            bool bayShown = false;
            for (int e = 0; e < bay->childCount(); ++e) {
                QTreeWidgetItem *equip = bay->child(e);
                bool equipShown = false;
                for (int p = 0; p < equip->childCount(); ++p) {
                    QTreeWidgetItem *point = equip->child(p);
                    const HTDAYSTORE &item = m_registrations.at(point->data(0, kIndexRole).toInt());
                    const QString haystack =
                        item.SIGNAME + item.SITENAME + item.BAYNAME + item.EQUIPNAME;
                    const bool shown =
                        item.SIGTYPE == m_kind->checkedId() &&
                        item.STOREMODE == m_mode->checkedId() &&
                        (text.isEmpty() || haystack.contains(text, Qt::CaseInsensitive));
                    point->setHidden(!shown);
                    equipShown = equipShown || shown;
                }
                equip->setHidden(!equipShown);
                bayShown = bayShown || equipShown;
            }
            bay->setHidden(!bayShown);
            siteShown = siteShown || bayShown;
        }
        site->setHidden(!siteShown);
    }
}

int SignalPickerDialog::visiblePoints() const {
    int count = 0;
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if (!(*it)->data(0, kIndexRole).isNull() && !(*it)->isHidden()) {
            ++count;
        }
    }
    return count;
}

void SignalPickerDialog::onItemChanged(QTreeWidgetItem *item) {
    if (m_updating || item->data(0, kIndexRole).isNull()) {
        return;
    }
    const int index = item->data(0, kIndexRole).toInt();
    const bool on = item->checkState(0) == Qt::Checked;
    if (on && !m_chosen.contains(index)) {
        m_chosen.append(index);
    } else if (!on) {
        m_chosen.removeAll(index);
    }
    refreshChosen();
}

void SignalPickerDialog::refreshChosen() {
    m_list->clear();
    for (int i = 0; i < m_chosen.size(); ++i) {
        m_list->addItem(tr("%1. %2").arg(i + 1).arg(pointText(m_registrations.at(m_chosen.at(i)))));
    }
}

int SignalPickerDialog::indexOf(qint64 registrationId) const {
    for (int i = 0; i < m_registrations.size(); ++i) {
        if (m_registrations.at(i).ID == registrationId) {
            return i;
        }
    }
    return -1;
}

void SignalPickerDialog::check(qint64 registrationId, bool on) {
    const int index = indexOf(registrationId);
    for (QTreeWidgetItemIterator it(m_tree); *it != nullptr; ++it) {
        if (!(*it)->data(0, kIndexRole).isNull() && (*it)->data(0, kIndexRole).toInt() == index) {
            (*it)->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
        }
    }
}

void SignalPickerDialog::setFilterText(const QString &text) {
    m_filter->setText(text);
}

void SignalPickerDialog::moveSelected(int row, int delta) {
    const int target = row + delta;
    if (row < 0 || row >= m_chosen.size() || target < 0 || target >= m_chosen.size()) {
        return;
    }
    m_chosen.move(row, target);
    refreshChosen();
    m_list->setCurrentRow(target);
}

QList<HTDAYSTORE> SignalPickerDialog::selected() const {
    QList<HTDAYSTORE> out;
    for (int i = 0; i < m_chosen.size(); ++i) {
        out.append(m_registrations.at(m_chosen.at(i)));
    }
    return out;
}

int SignalPickerDialog::valueType() const {
    return m_valueType->currentData().toInt();
}

int SignalPickerDialog::decimals() const {
    return m_decimals->value();
}

} // namespace report
} // namespace arp
