#include "arp/history/point_tree.h"

#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QHBoxLayout>
#include <QHash>
#include <QLabel>
#include <QLineEdit>
#include <QRadioButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

namespace arp {
namespace history {
namespace {

const int kIdRole = Qt::UserRole + 1;
const int kTypeRole = Qt::UserRole + 2;

}  // namespace

PointTree::PointTree(QWidget *parent) : QWidget(parent), m_maxChecked(8), m_updating(false) {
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
    connect(m_search, &QLineEdit::textChanged, this, &PointTree::applyFilter);
    connect(m_types,
            static_cast<void (QButtonGroup::*)(QAbstractButton *)>(&QButtonGroup::buttonClicked),
            this, [this](QAbstractButton *) { applyFilter(); });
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

void PointTree::setMaxChecked(int count) { m_maxChecked = qMax(1, count); }

/* 树：厂站 → 间隔 → 设备 → 点。空名称的层写「（未命名）」。 */
void PointTree::rebuild() {
    m_updating = true;
    m_tree->clear();
    QHash<QString, QTreeWidgetItem *> nodes;
    const QString unnamed = tr("（未命名）");
    for (int i = 0; i < m_registrations.size(); ++i) {
        const HTDAYSTORE &item = m_registrations.at(i);
        const QString names[] = {item.SITENAME.isEmpty() ? unnamed : item.SITENAME,
                                 item.BAYNAME.isEmpty() ? unnamed : item.BAYNAME,
                                 item.EQUIPNAME.isEmpty() ? unnamed : item.EQUIPNAME};
        QTreeWidgetItem *parent = nullptr;
        QString path;
        for (int level = 0; level < 3; ++level) {
            path += QLatin1Char('\x1f') + names[level];
            QTreeWidgetItem *node = nodes.value(path, nullptr);
            if (node == nullptr) {
                node =
                    parent == nullptr ? new QTreeWidgetItem(m_tree) : new QTreeWidgetItem(parent);
                node->setText(0, names[level]);
                nodes.insert(path, node);
            }
            parent = node;
        }
        QTreeWidgetItem *leaf = new QTreeWidgetItem(parent);
        leaf->setText(0, registrationLabel(item));
        leaf->setToolTip(0, item.SITENAME + QLatin1Char(' ') + item.BAYNAME + QLatin1Char(' ') +
                                item.EQUIPNAME + QLatin1Char(' ') + registrationLabel(item));
        leaf->setData(0, kIdRole, item.ID);
        leaf->setData(0, kTypeRole, item.SIGTYPE);
        leaf->setFlags(leaf->flags() | Qt::ItemIsUserCheckable);
        leaf->setCheckState(0, m_checked.contains(item.ID) ? Qt::Checked : Qt::Unchecked);
    }
    m_tree->expandAll();
    m_updating = false;
    applyFilter();
}

/* 搜索在点名和上面三层的名称里找，不分大小写；类型按登记的 SIGTYPE。上层没有看得见的点时一起藏。 */
void PointTree::applyFilter() {
    const QString text = m_search->text().trimmed();
    const int type = m_types->checkedId();
    QList<QTreeWidgetItem *> leaves;
    QTreeWidgetItemIterator it(m_tree);
    while (*it != nullptr) {
        if ((*it)->childCount() == 0 && !(*it)->data(0, kIdRole).isNull()) {
            leaves << *it;
        }
        ++it;
    }
    QTreeWidgetItemIterator all(m_tree);
    while (*all != nullptr) {
        (*all)->setHidden(true);
        ++all;
    }
    for (int i = 0; i < leaves.size(); ++i) {
        QTreeWidgetItem *leaf = leaves.at(i);
        QString haystack;
        for (QTreeWidgetItem *node = leaf; node != nullptr; node = node->parent()) {
            haystack += node->text(0) + QLatin1Char(' ');
        }
        const bool typeOk = type <= 0 || leaf->data(0, kTypeRole).toInt() == type;
        const bool textOk = text.isEmpty() || haystack.contains(text, Qt::CaseInsensitive);
        if (typeOk && textOk) {
            for (QTreeWidgetItem *node = leaf; node != nullptr; node = node->parent()) {
                node->setHidden(false);
            }
        }
    }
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

void PointTree::setFilterText(const QString &text) { m_search->setText(text); }

void PointTree::setTypeFilter(int sigType) {
    QAbstractButton *button = m_types->button(sigType);
    if (button != nullptr) {
        button->setChecked(true);
    }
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
