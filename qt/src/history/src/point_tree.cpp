#include "arp/history/point_tree.h"

#include "arp/hisstore/registration_list.h"
#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace arp {
namespace history {
namespace {

const int kIdRole = Qt::UserRole + 1;
const int kTypeRole = Qt::UserRole + 2;
const int kSearchRole = Qt::UserRole + 3;
// 搜索框交互输入去抖间隔（毫秒），避免大点表下逐键重排整棵树。
const int kFilterDebounceMs = 200;

}  // namespace

PointTree::PointTree(QWidget *parent)
    : QWidget(parent), m_filterTimer(new QTimer(this)), m_maxChecked(8), m_updating(false) {
    setObjectName(QStringLiteral("history.pointTree"));
    const int gap = ui::Metrics::gap();
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(gap);
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("history.pointSearch"));
    m_search->setPlaceholderText(tr("搜索点名、厂站、间隔或设备"));
    m_search->setClearButtonEnabled(true);
    layout->addWidget(m_search);
    QHBoxLayout *types = new QHBoxLayout;
    types->setSpacing(gap);
    m_types = new QButtonGroup(this);
    const QString names[] = {tr("全部"), tr("遥测"), tr("遥脉")};
    const int values[] = {0, int(kSigTypeAnalog), int(kSigTypePower)};
    for (int i = 0; i < 3; ++i) {
        QRadioButton *button = new QRadioButton(names[i], this);
        m_types->addButton(button, values[i]);
        types->addWidget(button);
        button->setChecked(i == 0);
    }
    types->addStretch(1);
    layout->addLayout(types);
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("history.pointTreeView"));
    m_tree->setHeaderHidden(true);
    layout->addWidget(m_tree, 1);
    m_hint = new QLabel(this);
    m_hint->setObjectName(QStringLiteral("history.pointHint"));
    m_hint->setWordWrap(true);
    ui::TextRoles::apply(m_hint, ui::TextRole::Hint);
    layout->addWidget(m_hint);
    m_filterTimer->setSingleShot(true);
    m_filterTimer->setInterval(kFilterDebounceMs);
    connect(m_filterTimer, &QTimer::timeout, this, &PointTree::applyFilter);
    connect(m_search, &QLineEdit::textChanged, this,
            [this](const QString &) { m_filterTimer->start(); });
    connect(m_search, &QLineEdit::returnPressed, this, [this]() {
        m_filterTimer->stop();
        applyFilter();
    });
    connect(m_types,
            static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked),
            this, [this](QAbstractButton *) {
                m_filterTimer->stop();
                applyFilter();
            });
    connect(m_tree, &QTreeWidget::itemChanged, this, &PointTree::onItemChanged);
}

void PointTree::setRegistrations(const QList<HTDAYSTORE> &registrations) {
    m_registrations = registrations;
    QList<qint64> kept;
    for (int i = 0; i < m_checked.size(); ++i) {
        for (int r = 0; r < registrations.size(); ++r) {
            if (registrations.at(r).ID == m_checked.at(i)) {
                kept << m_checked.at(i);
            }
        }
    }
    m_checked = kept;
    rebuild();
}

void PointTree::addLeaf(QTreeWidgetItem *parent, const QString &ancestorText,
                        const HTDAYSTORE &item) {
    QTreeWidgetItem *leaf = new QTreeWidgetItem(parent);
    const QString label = registrationLabel(item);
    leaf->setText(0, label);
    leaf->setToolTip(0, item.SITENAME + QLatin1Char(' ') + item.BAYNAME + QLatin1Char(' ') +
                            item.EQUIPNAME + QLatin1Char(' ') + label);
    leaf->setData(0, kIdRole, item.ID);
    leaf->setData(0, kTypeRole, item.SIGTYPE);
    leaf->setData(0, kSearchRole, ancestorText + label);
    leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
    leaf->setCheckState(0, m_checked.contains(item.ID) ? Qt::Checked : Qt::Unchecked);
}

void PointTree::setMaxChecked(int count) { m_maxChecked = qMax(1, count); }

/* 树：厂站 → 间隔 → 设备 → 点，分组用 hisstore 共用登记清单的树。空名称的层写「（未命名）」。 */
void PointTree::rebuild() {
    m_updating = true;
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
    hisstore::RegistrationList list;
    list.setRegistrations(m_registrations);
    const QList<hisstore::SiteGroup> sites = list.tree();
    const QString unnamed = tr("（未命名）");
    const auto named = [&unnamed](const QString &name) { return name.isEmpty() ? unnamed : name; };
    for (int s = 0; s < sites.size(); ++s) {
        QTreeWidgetItem *site = new QTreeWidgetItem(m_tree);
        const QString siteLabel = named(sites.at(s).SITENAME);
        site->setText(0, siteLabel);
        for (int b = 0; b < sites.at(s).bays.size(); ++b) {
            const hisstore::BayGroup &bayGroup = sites.at(s).bays.at(b);
            QTreeWidgetItem *bay = new QTreeWidgetItem(site);
            const QString bayLabel = named(bayGroup.BAYNAME);
            bay->setText(0, bayLabel);
            for (int e = 0; e < bayGroup.equipments.size(); ++e) {
                const hisstore::EquipGroup &equipGroup = bayGroup.equipments.at(e);
                QTreeWidgetItem *equip = new QTreeWidgetItem(bay);
                const QString equipLabel = named(equipGroup.EQUIPNAME);
                equip->setText(0, equipLabel);
                const QString ancestorText = siteLabel + QLatin1Char(' ') + bayLabel +
                                             QLatin1Char(' ') + equipLabel + QLatin1Char(' ');
                for (int p = 0; p < equipGroup.points.size(); ++p) {
                    addLeaf(equip, ancestorText, m_registrations.at(equipGroup.points.at(p)));
                }
            }
        }
    }
    m_tree->expandAll();
    m_tree->setUpdatesEnabled(true);
    m_updating = false;
    m_filterTimer->stop();
    applyFilter();
}

/* 搜索在点名和上面三层的名称里找，不分大小写；类型按登记的 SIGTYPE。
 * 自底向上计算显隐并仅在状态变化时调用 setHidden，避免全树先藏后显触发布局震荡。 */
void PointTree::applyFilter() {
    const QString text = m_search->text().trimmed();
    const int type = m_types->checkedId();
    m_tree->setUpdatesEnabled(false);
    for (int s = 0; s < m_tree->topLevelItemCount(); ++s) {
        QTreeWidgetItem *site = m_tree->topLevelItem(s);
        bool siteVisible = false;
        for (int b = 0; b < site->childCount(); ++b) {
            QTreeWidgetItem *bay = site->child(b);
            bool bayVisible = false;
            for (int e = 0; e < bay->childCount(); ++e) {
                QTreeWidgetItem *equip = bay->child(e);
                bool equipVisible = false;
                for (int p = 0; p < equip->childCount(); ++p) {
                    QTreeWidgetItem *leaf = equip->child(p);
                    const bool typeOk = type <= 0 || leaf->data(0, kTypeRole).toInt() == type;
                    const bool textOk =
                        text.isEmpty() ||
                        leaf->data(0, kSearchRole).toString().contains(text, Qt::CaseInsensitive);
                    const bool hide = !(typeOk && textOk);
                    if (leaf->isHidden() != hide) {
                        leaf->setHidden(hide);
                    }
                    if (!hide) {
                        equipVisible = true;
                    }
                }
                const bool hideEquip = !equipVisible;
                if (equip->isHidden() != hideEquip) {
                    equip->setHidden(hideEquip);
                }
                if (equipVisible) {
                    bayVisible = true;
                }
            }
            const bool hideBay = !bayVisible;
            if (bay->isHidden() != hideBay) {
                bay->setHidden(hideBay);
            }
            if (bayVisible) {
                siteVisible = true;
            }
        }
        const bool hideSite = !siteVisible;
        if (site->isHidden() != hideSite) {
            site->setHidden(hideSite);
        }
    }
    m_tree->setUpdatesEnabled(true);
}

void PointTree::onItemChanged(QTreeWidgetItem *item) {
    if (m_updating || item->data(0, kIdRole).isNull()) {
        return;
    }
    const qint64 id = item->data(0, kIdRole).toLongLong();
    const bool on = item->checkState(0) == Qt::Checked;
    if (on && !m_checked.contains(id)) {
        if (m_checked.size() >= m_maxChecked) {
            m_updating = true;
            item->setCheckState(0, Qt::Unchecked);
            m_updating = false;
            m_hint->setText(tr("最多同时选 %1 个点，先去掉一个再勾").arg(m_maxChecked));
            return;
        }
        m_checked << id;
    } else if (!on) {
        m_checked.removeAll(id);
    }
    m_hint->clear();
    emit checkedChanged();
}

QTreeWidgetItem *PointTree::itemOf(qint64 registrationId) const {
    QTreeWidgetItemIterator it(m_tree);
    while (*it != nullptr) {
        if (!(*it)->data(0, kIdRole).isNull() &&
            (*it)->data(0, kIdRole).toLongLong() == registrationId) {
            return *it;
        }
        ++it;
    }
    return nullptr;
}

bool PointTree::setChecked(qint64 registrationId, bool on) {
    QTreeWidgetItem *item = itemOf(registrationId);
    if (item == nullptr) {
        return false;
    }
    item->setCheckState(0, on ? Qt::Checked : Qt::Unchecked);
    return m_checked.contains(registrationId) == on;
}

QList<HTDAYSTORE> PointTree::checked() const {
    QList<HTDAYSTORE> out;
    for (int i = 0; i < m_checked.size(); ++i) {
        for (int r = 0; r < m_registrations.size(); ++r) {
            if (m_registrations.at(r).ID == m_checked.at(i)) {
                out << m_registrations.at(r);
                break;
            }
        }
    }
    return out;
}

QList<qint64> PointTree::checkedIds() const { return m_checked; }

void PointTree::setFilterText(const QString &text) {
    m_search->setText(text);
    m_filterTimer->stop();
    applyFilter();
}

void PointTree::setTypeFilter(int sigType) {
    QAbstractButton *button = m_types->button(sigType);
    if (button != nullptr) {
        button->setChecked(true);
    }
    m_filterTimer->stop();
    applyFilter();
}

int PointTree::visiblePoints() const {
    int count = 0;
    QTreeWidgetItemIterator it(m_tree);
    while (*it != nullptr) {
        if (!(*it)->data(0, kIdRole).isNull() && !(*it)->isHidden()) {
            ++count;
        }
        ++it;
    }
    return count;
}

QString PointTree::hintText() const { return m_hint->text(); }

}  // namespace history
}  // namespace arp
