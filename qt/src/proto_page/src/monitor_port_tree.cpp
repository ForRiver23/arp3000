#include "arp/proto_page/monitor_port_tree.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"

#include <QBrush>
#include <QDateTime>
#include <QFrame>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {
namespace {

const int kKindRole = Qt::UserRole + 1;
const int kIdRole = Qt::UserRole + 2;
// 同一层里的次序：先比 kRankRole（节点、板卡在前，不归板卡的端口其次，61850 装置最后），再比
// kOrderRole（节点逻辑号、板卡的 SEQINNODE、板内序号），最后比编号。
const int kRankRole = Qt::UserRole + 3;
const int kOrderRole = Qt::UserRole + 4;
// 端口那一行灰显（没在跑）。
const int kIdleRole = Qt::UserRole + 5;
const int kKindModule = 0;
const int kKindPort = 1;
const int kKindNode = 2;
const int kKindBoard = 3;

// 模块的排列：前置规约在最前（端口都在它下面），其余照 NS3000 报文监视的顺序。
const MonitorModule kModuleOrder[] = {kModuleFrontProtocol, kModuleServer,       kModuleRealtimeDb,
                                      kModuleClient,        kModuleOnlineDbEdit, kModuleWfKeyComm};

QIcon paintLamp(PortLink link, int side) {
    QPixmap pixmap(side, side);
    pixmap.fill(Qt::transparent);
    if (link != PortLink::Unknown) {
        QPainter painter(&pixmap);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(ui::StatusColors::lamp(link == PortLink::Down));
        painter.drawEllipse(QRectF(side * 0.2, side * 0.2, side * 0.6, side * 0.6));
    }
    return QIcon(pixmap);
}

bool sortsBefore(const QTreeWidgetItem *a, const QTreeWidgetItem *b) {
    const int rankA = a->data(0, kRankRole).toInt();
    const int rankB = b->data(0, kRankRole).toInt();
    if (rankA != rankB) {
        return rankA < rankB;
    }
    const qint64 orderA = a->data(0, kOrderRole).toLongLong();
    const qint64 orderB = b->data(0, kOrderRole).toLongLong();
    if (orderA != orderB) {
        return orderA < orderB;
    }
    return a->data(0, kIdRole).toLongLong() < b->data(0, kIdRole).toLongLong();
}

QTreeWidgetItem *newItem(int kind, qint64 id, int rank, qint64 order) {
    QTreeWidgetItem *item = new QTreeWidgetItem;
    item->setData(0, kKindRole, kind);
    item->setData(0, kIdRole, id);
    item->setData(0, kRankRole, rank);
    item->setData(0, kOrderRole, order);
    return item;
}

void insertSorted(QTreeWidgetItem *parent, QTreeWidgetItem *item) {
    int row = 0;
    while (row < parent->childCount() && sortsBefore(parent->child(row), item)) {
        ++row;
    }
    parent->insertChild(row, item);
}

void collectPorts(const QTreeWidgetItem *item, QSet<qint64> *ports) {
    for (int i = 0; i < item->childCount(); ++i) {
        const QTreeWidgetItem *child = item->child(i);
        if (child->data(0, kKindRole).toInt() == kKindPort) {
            ports->insert(child->data(0, kIdRole).toLongLong());
        } else {
            collectPorts(child, ports);
        }
    }
}

QString countsText(qint64 received, qint64 sent) {
    return ProtoPageUi::tr("收 %1  发 %2").arg(received).arg(sent);
}

QString durationText(qint64 seconds) {
    const qint64 hours = seconds / 3600;
    return QStringLiteral("%1:%2:%3")
        .arg(hours, 2, 10, QLatin1Char('0'))
        .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0'))
        .arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

}  // namespace

MonitorPortTree::MonitorPortTree(QWidget *parent)
    : QWidget(parent), m_lampSide(0), m_directory(nullptr) {
    setObjectName(QStringLiteral("MonitorPortTree"));
    QVBoxLayout *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(ui::Metrics::gap());
    QLabel *title = new QLabel(tr("端口"), this);
    ui::TextRoles::apply(title, ui::TextRole::Title);
    layout->addWidget(title);
    m_tree = new QTreeWidget(this);
    m_tree->setObjectName(QStringLiteral("MonitorPortTreeView"));
    m_tree->setColumnCount(2);
    m_tree->setHeaderHidden(true);
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setIndentation(qMax(12, ui::Metrics::treeIndent(m_tree->fontMetrics()) - 4));
    m_tree->header()->setStretchLastSection(false);
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    for (int i = 0; i < kModuleCount; ++i) {
        m_moduleCounts << Counts();
        m_moduleItems << nullptr;
    }
    for (int i = 0; i < kModuleCount; ++i) {
        const MonitorModule module = kModuleOrder[i];
        QTreeWidgetItem *item = new QTreeWidgetItem(m_tree);
        item->setText(0, ProtoPageUi::moduleText(module));
        item->setData(0, kKindRole, kKindModule);
        item->setData(0, kIdRole, int(module));
        m_moduleItems[module] = item;
        refreshModuleItem(module);
    }
    m_moduleItems.at(kModuleFrontProtocol)->setExpanded(true);
    layout->addWidget(m_tree, 1);
    QFrame *divider = new QFrame(this);
    divider->setFrameShape(QFrame::HLine);
    divider->setFrameShadow(QFrame::Plain);
    layout->addWidget(divider);
    QLabel *statsTitle = new QLabel(tr("统计"), this);
    ui::TextRoles::apply(statsTitle, ui::TextRole::Title);
    layout->addWidget(statsTitle);
    m_totals = new QLabel(this);
    m_totals->setObjectName(QStringLiteral("MonitorTotals"));
    m_totals->setWordWrap(true);
    layout->addWidget(m_totals);
    refreshTotals();
    connect(m_tree, &QTreeWidget::itemSelectionChanged, this, &MonitorPortTree::selectionChanged);
}

void MonitorPortTree::setPortDirectory(const PortDirectory *directory) {
    m_directory = directory;
    rebuildPorts();
}

/* 前置规约下重新排：已经列着的（有过报文或状态的）和组态里的端口，按来源给的节点、板卡挂。 */
void MonitorPortTree::rebuildPorts() {
    QList<qint64> ids = m_portItems.keys();
    if (m_directory != nullptr) {
        ids += m_directory->portIds();
    }
    qDeleteAll(m_moduleItems.at(kModuleFrontProtocol)->takeChildren());
    m_portItems.clear();
    m_nodeItems.clear();
    m_boardItems.clear();
    for (int i = 0; i < ids.size(); ++i) {
        if (hasPort(ids.at(i)) && !m_portItems.contains(ids.at(i))) {
            refreshPortItem(portItem(ids.at(i)));
        }
    }
}

/* 端口挂在所属节点、板卡下面，同组态树；不知道归哪个节点的按编号排在前置规约下、节点后面。 */
QTreeWidgetItem *MonitorPortTree::portItem(qint64 portId) {
    QTreeWidgetItem *item = m_portItems.value(portId, nullptr);
    if (item != nullptr) {
        return item;
    }
    PortInfo info;
    if (m_directory != nullptr) {
        m_directory->portInfo(portId, &info);
    }
    if (info.node < 0) {
        item = newItem(kKindPort, portId, 1, portId);
        insertSorted(m_moduleItems.at(kModuleFrontProtocol), item);
    } else {
        item = newItem(kKindPort, portId, portId < 0 ? 2 : 1, info.order);
        insertSorted(info.board >= 0 ? boardItem(info) : nodeItem(info), item);
    }
    m_portItems.insert(portId, item);
    return item;
}

QTreeWidgetItem *MonitorPortTree::nodeItem(const PortInfo &info) {
    QTreeWidgetItem *item = m_nodeItems.value(info.node, nullptr);
    if (item != nullptr) {
        return item;
    }
    item = newItem(kKindNode, info.node, 0, info.node);
    item->setText(0, info.nodeName.isEmpty() ? tr("逻辑节点 %1").arg(info.node) : info.nodeName);
    item->setToolTip(0, item->text(0));
    insertSorted(m_moduleItems.at(kModuleFrontProtocol), item);
    item->setExpanded(true);
    m_nodeItems.insert(info.node, item);
    return item;
}

QTreeWidgetItem *MonitorPortTree::boardItem(const PortInfo &info) {
    QTreeWidgetItem *item = m_boardItems.value(info.board, nullptr);
    if (item != nullptr) {
        return item;
    }
    QTreeWidgetItem *node = nodeItem(info);
    item = newItem(kKindBoard, info.board, 0, info.boardOrder);
    item->setText(0, ProtoPageUi::boardText(info.boardName));
    item->setToolTip(0, node->text(0) + QLatin1Char('\n') + item->text(0));
    insertSorted(node, item);
    item->setExpanded(true);
    m_boardItems.insert(info.board, item);
    return item;
}

/* 三种状态灯按字高画一次，每秒重写端口行时不再重画。 */
QIcon MonitorPortTree::lampIcon(PortLink link) {
    const int side = m_tree->fontMetrics().height();
    if (side != m_lampSide) {
        m_lampSide = side;
        m_lamps[int(PortLink::Unknown)] = paintLamp(PortLink::Unknown, side);
        m_lamps[int(PortLink::Up)] = paintLamp(PortLink::Up, side);
        m_lamps[int(PortLink::Down)] = paintLamp(PortLink::Down, side);
    }
    return m_lamps[int(link)];
}

void MonitorPortTree::noteRecords(const MonitorRecordList &records) {
    QSet<int> touchedModules;
    QSet<qint64> touchedPorts;
    for (int i = 0; i < records.size(); ++i) {
        const MonitorRecord &record = records.at(i);
        const bool sent = record.direction == kDirSend;
        const bool failed = ProtoPageUi::parseFailed(record);
        const int module = static_cast<int>(record.module);
        if (module >= 0 && module < kModuleCount) {
            Counts &counts = m_moduleCounts[module];
            (sent ? counts.sent : counts.received) += 1;
            counts.errors += failed ? 1 : 0;
            touchedModules.insert(module);
        }
        (sent ? m_total.sent : m_total.received) += 1;
        m_total.errors += failed ? 1 : 0;
        if (hasPort(record.endpoint.portId)) {
            Counts &counts = m_portCounts[record.endpoint.portId];
            (sent ? counts.sent : counts.received) += 1;
            counts.errors += failed ? 1 : 0;
            touchedPorts.insert(record.endpoint.portId);
        }
    }
    for (QSet<qint64>::const_iterator it = touchedPorts.constBegin(); it != touchedPorts.constEnd();
         ++it) {
        refreshPortItem(portItem(*it));
    }
    for (QSet<int>::const_iterator it = touchedModules.constBegin();
         it != touchedModules.constEnd(); ++it) {
        refreshModuleItem(*it);
    }
    refreshTotals();
}

void MonitorPortTree::addPorts(const QList<qint64> &portIds) {
    for (int i = 0; i < portIds.size(); ++i) {
        if (hasPort(portIds.at(i))) {
            refreshPortItem(portItem(portIds.at(i)));
        }
    }
}

void MonitorPortTree::clearCounts() {
    m_portCounts.clear();
    for (int i = 0; i < m_moduleCounts.size(); ++i) {
        m_moduleCounts[i] = Counts();
        refreshModuleItem(i);
    }
    m_total = Counts();
    for (QMap<qint64, QTreeWidgetItem *>::const_iterator it = m_portItems.constBegin();
         it != m_portItems.constEnd(); ++it) {
        refreshPortItem(it.value());
    }
    refreshTotals();
}

void MonitorPortTree::refreshLinks() {
    for (QMap<qint64, QTreeWidgetItem *>::const_iterator it = m_portItems.constBegin();
         it != m_portItems.constEnd(); ++it) {
        refreshPortItem(it.value());
    }
}

/*
 * 端口一行：状态灯、端口名；第二列写收发条数，断开时写断了多久。窗口打开以后没有报文、又没在跑的口
 * 灰显，第二列写原因：组态里没启用写「未启用」，连着前置而前置没报这个口写「前置未报」。
 * 悬停看全部。
 */
void MonitorPortTree::refreshPortItem(QTreeWidgetItem *item) {
    const qint64 portId = item->data(0, kIdRole).toLongLong();
    PortInfo info;
    if (m_directory != nullptr) {
        m_directory->portInfo(portId, &info);
    }
    const Counts counts = m_portCounts.value(portId);
    const qint64 received = info.receivedTotal >= 0 ? info.receivedTotal : counts.received;
    const qint64 sent = info.sentTotal >= 0 ? info.sentTotal : counts.sent;
    QString status = countsText(received, sent);
    if (info.link == PortLink::Down && info.downSince.isValid()) {
        const qint64 seconds = qMax<qint64>(0, info.downSince.secsTo(QDateTime::currentDateTime()));
        status = tr("断开 %1").arg(durationText(seconds));
    }
    const bool quiet = counts.received == 0 && counts.sent == 0;
    QString why;
    if (quiet && !info.opened) {
        status = tr("未启用");
        why = tr("组态里这个口没有启用，前置不起它");
    } else if (quiet && info.run == PortRun::NotReported) {
        status = tr("前置未报");
        why =
            tr("本机前置没有报这个口：口不归本机、规约前置还不支持，"
               "或前置还没把这类口接进监视（如调度转发）");
    }
    const bool idle = !why.isEmpty();
    const QBrush text =
        idle ? QBrush(m_tree->palette().color(QPalette::Active, QPalette::PlaceholderText))
             : QBrush();
    item->setData(0, kIdleRole, idle);
    item->setForeground(0, text);
    item->setForeground(1, text);
    item->setIcon(0, lampIcon(idle ? PortLink::Unknown : info.link));
    item->setText(0, ProtoPageUi::portLabel(portId, m_directory));
    item->setText(1, status);
    QString tip = ProtoPageUi::portPlaceText(portId, m_directory);
    if (idle) {
        tip += QLatin1Char('\n') + why;
    } else {
        tip += QLatin1Char('\n') + countsText(received, sent);
        if (counts.errors > 0) {
            tip += QLatin1Char('\n') + tr("解析失败 %1").arg(counts.errors);
        }
        if (info.link != PortLink::Unknown) {
            tip += QLatin1Char('\n') + (info.link == PortLink::Up ? tr("通") : status);
        }
    }
    item->setToolTip(0, tip);
    item->setToolTip(1, tip);
}

void MonitorPortTree::refreshModuleItem(int module) {
    QTreeWidgetItem *item = m_moduleItems.value(module, nullptr);
    if (item == nullptr) {
        return;
    }
    const Counts &counts = m_moduleCounts.at(module);
    item->setText(1, countsText(counts.received, counts.sent));
    item->setToolTip(0, item->text(0) + QLatin1Char('\n') + item->text(1));
    item->setToolTip(1, item->toolTip(0));
}

void MonitorPortTree::refreshTotals() {
    m_totals->setText(tr("收 %1　发 %2　解析失败 %3")
                          .arg(m_total.received)
                          .arg(m_total.sent)
                          .arg(m_total.errors));
    if (m_total.errors > 0) {
        QPalette pal = palette();
        pal.setColor(QPalette::WindowText,
                     ui::StatusColors::paperForeground(ui::StatusTone::LowAlarm, true));
        m_totals->setPalette(pal);
    } else {
        m_totals->setPalette(palette());
    }
}

QSet<qint64> MonitorPortTree::selectedPorts() const {
    QSet<qint64> ports;
    const QList<QTreeWidgetItem *> items = m_tree->selectedItems();
    for (int i = 0; i < items.size(); ++i) {
        const int kind = items.at(i)->data(0, kKindRole).toInt();
        if (kind == kKindPort) {
            ports.insert(items.at(i)->data(0, kIdRole).toLongLong());
        } else if (kind == kKindNode || kind == kKindBoard) {
            collectPorts(items.at(i), &ports);
        }
    }
    return ports;
}

QSet<int> MonitorPortTree::selectedModules() const {
    QSet<int> modules;
    const QList<QTreeWidgetItem *> items = m_tree->selectedItems();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->data(0, kKindRole).toInt() == kKindModule) {
            modules.insert(items.at(i)->data(0, kIdRole).toInt());
        }
    }
    return modules;
}

void MonitorPortTree::selectPorts(const QList<qint64> &portIds) {
    m_tree->clearSelection();
    for (int i = 0; i < portIds.size(); ++i) {
        QTreeWidgetItem *item = m_portItems.value(portIds.at(i), nullptr);
        if (item != nullptr) {
            item->setSelected(true);
        }
    }
}

QList<qint64> MonitorPortTree::ports() const { return m_portItems.keys(); }

QString MonitorPortTree::portStatusText(qint64 portId) const {
    QTreeWidgetItem *item = m_portItems.value(portId, nullptr);
    return item == nullptr ? QString() : item->text(1);
}

QStringList MonitorPortTree::portPath(qint64 portId) const {
    QStringList path;
    const QTreeWidgetItem *item = m_portItems.value(portId, nullptr);
    for (const QTreeWidgetItem *up = item == nullptr ? nullptr : item->parent(); up != nullptr;
         up = up->parent()) {
        path.prepend(up->text(0));
    }
    return path;
}

bool MonitorPortTree::portIdle(qint64 portId) const {
    QTreeWidgetItem *item = m_portItems.value(portId, nullptr);
    return item != nullptr && item->data(0, kIdleRole).toBool();
}

PortLink MonitorPortTree::portLink(qint64 portId) const {
    PortInfo info;
    if (m_directory != nullptr && m_portItems.contains(portId)) {
        m_directory->portInfo(portId, &info);
    }
    return info.link;
}

MonitorPortTree::Counts MonitorPortTree::totals() const { return m_total; }

}  // namespace proto_page
}  // namespace arp
