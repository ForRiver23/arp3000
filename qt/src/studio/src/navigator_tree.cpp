#include "arp/studio/navigator_tree.h"

#include "arp/studio/studio_context.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "studio_ui.h"

#include <QHeaderView>
#include <QLineEdit>
#include <QMimeData>
#include <QStyledItemDelegate>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace studio {

namespace {

const int kPageKeyRole = Qt::UserRole + 1;
const int kNodeKeyRole = Qt::UserRole + 2;
const int kMimeTypeRole = Qt::UserRole + 3;
const int kMimeDataRole = Qt::UserRole + 4;

/* 导航树的行高：正文行高再加一个间距，图标和文字在行里垂直居中（docs/ui/studio-frame.md
 * 图标与树形菜单）。 */
class RowDelegate : public QStyledItemDelegate {
public:
    explicit RowDelegate(QObject *parent) : QStyledItemDelegate(parent) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        size.setHeight(qMax(size.height(), arp::ui::Metrics::rowHeight(option.fontMetrics) +
                                               arp::ui::Metrics::gap()));
        return size;
    }
};

/* 带拖放数据的树：拖动时把节点上记的 MIME 类型和数据放进拖放内容。 */
class DragTree : public QTreeWidget {
public:
    explicit DragTree(QWidget *parent) : QTreeWidget(parent) {}

protected:
    QStringList mimeTypes() const override {
        QStringList types;
        QTreeWidgetItemIterator it(const_cast<DragTree *>(this));
        while (*it) {
            const QString type = (*it)->data(0, kMimeTypeRole).toString();
            if (!type.isEmpty() && !types.contains(type)) {
                types.append(type);
            }
            ++it;
        }
        return types;
    }

    QMimeData *mimeData(const QList<QTreeWidgetItem *> items) const override {
        if (items.isEmpty()) {
            return nullptr;
        }
        const QString type = items.first()->data(0, kMimeTypeRole).toString();
        if (type.isEmpty()) {
            return nullptr;
        }
        QMimeData *mime = new QMimeData;
        mime->setData(type, items.first()->data(0, kMimeDataRole).toByteArray());
        mime->setText(items.first()->text(0));
        return mime;
    }

    Qt::DropActions supportedDropActions() const override { return Qt::CopyAction; }
};

QString textPath(const QTreeWidgetItem *item) {
    QStringList parts;
    for (const QTreeWidgetItem *p = item; p != nullptr; p = p->parent()) {
        parts.prepend(p->text(0));
    }
    return parts.join(QLatin1Char('/'));
}

/* 节点或它的子孙有一个匹配就显示；匹配的节点展开到可见。 */
bool filterItem(QTreeWidgetItem *item, const QString &text) {
    bool anyChild = false;
    for (int i = 0; i < item->childCount(); ++i) {
        if (filterItem(item->child(i), text)) {
            anyChild = true;
        }
    }
    const bool self = text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive) ||
                      item->toolTip(0).contains(text, Qt::CaseInsensitive);
    const bool shown = self || anyChild;
    item->setHidden(!shown);
    if (!text.isEmpty() && anyChild) {
        item->setExpanded(true);
    }
    return shown;
}

}  // namespace

NavigatorTree::NavigatorTree(StudioContext *context, QWidget *parent)
    : QWidget(parent),
      m_context(context),
      m_tree(new DragTree(this)),
      m_search(new QLineEdit(this)),
      m_rebuildDepth(0) {
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    // 层级缩进一个字高加一个间距；悬停高亮要鼠标跟踪；分组和页节点前面一个 16 像素的单色图标。
    m_tree->setIndentation(fontMetrics().height() + arp::ui::Metrics::gap());
    m_tree->setItemDelegate(new RowDelegate(m_tree));
    m_tree->setIconSize(QSize(16, 16));
    m_tree->setMouseTracking(true);
    m_tree->viewport()->setAttribute(Qt::WA_Hover, true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    m_tree->setDragEnabled(true);
    m_tree->setDragDropMode(QAbstractItemView::DragOnly);
    m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
    m_tree->setExpandsOnDoubleClick(true);
    m_search->setClearButtonEnabled(true);
    m_search->setPlaceholderText(StudioUi::tr("搜索名称或编号"));

    QVBoxLayout *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(arp::ui::Metrics::gap());
    root->addWidget(m_search);
    root->addWidget(m_tree, 1);

    connect(m_tree, &QTreeWidget::itemActivated, this, &NavigatorTree::onActivated);
    connect(m_search, &QLineEdit::textChanged, this, &NavigatorTree::applyFilter);
    connect(m_tree, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
        emit contextMenuRequested(m_tree->itemAt(pos), m_tree->viewport()->mapToGlobal(pos));
    });
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *current, QTreeWidgetItem *) { emit currentNodeChanged(current); });
}

QTreeWidget *NavigatorTree::tree() const {
    return m_tree;
}

QLineEdit *NavigatorTree::searchBox() const {
    return m_search;
}

void NavigatorTree::setSearchPlaceholder(const QString &text) {
    m_search->setPlaceholderText(text);
}

QTreeWidgetItem *NavigatorTree::addNode(QTreeWidgetItem *parent, const QString &text,
                                        const QString &pageKey, const QString &nodeKey) {
    QTreeWidgetItem *item = parent == nullptr ? new QTreeWidgetItem(m_tree)
                                              : new QTreeWidgetItem(parent);
    item->setText(0, text);
    item->setData(0, kPageKeyRole, pageKey);
    item->setData(0, kNodeKeyRole, nodeKey);
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
    /* 打开页的节点是文档，其余是分组；挂了子节点的一律是分组。 */
    item->setIcon(0, arp::ui::Icons::icon(pageKey.isEmpty() ? arp::ui::IconKind::Folder
                                                            : arp::ui::IconKind::Document));
    if (parent != nullptr) {
        parent->setIcon(0, arp::ui::Icons::icon(arp::ui::IconKind::Folder));
    }
    return item;
}

void NavigatorTree::setDragData(QTreeWidgetItem *item, const QString &mimeType,
                                const QByteArray &data) {
    item->setData(0, kMimeTypeRole, mimeType);
    item->setData(0, kMimeDataRole, data);
    item->setFlags(item->flags() | Qt::ItemIsDragEnabled);
    // 能拖到画布上的叶子（信号、设备、图元）按文档节点画。
    if (item->childCount() == 0) {
        item->setIcon(0, arp::ui::Icons::icon(arp::ui::IconKind::Document));
    }
}

QString NavigatorTree::pageKeyOf(const QTreeWidgetItem *item) {
    return item == nullptr ? QString() : item->data(0, kPageKeyRole).toString();
}

QString NavigatorTree::nodeKeyOf(const QTreeWidgetItem *item) {
    if (item == nullptr) {
        return QString();
    }
    const QString node = item->data(0, kNodeKeyRole).toString();
    if (!node.isEmpty()) {
        return node;
    }
    const QString page = pageKeyOf(item);
    return page.isEmpty() ? textPath(item) : page;
}

QString NavigatorTree::selectedPageKey() const {
    return pageKeyOf(m_tree->currentItem());
}

QTreeWidgetItem *NavigatorTree::findNode(const QString &nodeKey) const {
    QTreeWidgetItemIterator it(m_tree);
    while (*it) {
        if (nodeKeyOf(*it) == nodeKey) {
            return *it;
        }
        ++it;
    }
    return nullptr;
}

bool NavigatorTree::selectNode(const QString &nodeKey) {
    QTreeWidgetItem *item = findNode(nodeKey);
    if (item == nullptr) {
        return false;
    }
    m_tree->setCurrentItem(item);
    m_tree->scrollToItem(item);
    return true;
}

void NavigatorTree::beginRebuild() {
    if (m_rebuildDepth++ > 0) {
        return;
    }
    m_expanded.clear();
    QTreeWidgetItemIterator it(m_tree);
    while (*it) {
        if ((*it)->isExpanded()) {
            m_expanded.insert(nodeKeyOf(*it));
        }
        ++it;
    }
    m_selected = nodeKeyOf(m_tree->currentItem());
    m_tree->setUpdatesEnabled(false);
    m_tree->clear();
}

void NavigatorTree::endRebuild() {
    if (m_rebuildDepth == 0 || --m_rebuildDepth > 0) {
        return;
    }
    QTreeWidgetItemIterator it(m_tree);
    while (*it) {
        if (m_expanded.contains(nodeKeyOf(*it))) {
            (*it)->setExpanded(true);
        }
        ++it;
    }
    if (!m_selected.isEmpty()) {
        selectNode(m_selected);
    }
    applyFilter();
    m_tree->setUpdatesEnabled(true);
}

void NavigatorTree::onActivated(QTreeWidgetItem *item, int column) {
    Q_UNUSED(column);
    const QString key = pageKeyOf(item);
    if (!key.isEmpty() && m_context != nullptr) {
        m_context->requestOpen(key);
    }
}

void NavigatorTree::applyFilter() {
    const QString text = m_search->text().trimmed();
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        filterItem(m_tree->topLevelItem(i), text);
    }
}

}  // namespace studio
}  // namespace arp
