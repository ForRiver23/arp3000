#include "arp/proto_page/monitor_port_tree.h"

#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"
#include "arp/ui/metrics.h"
#include "arp/ui/status_tone.h"
#include "arp/ui/text_role.h"

#include <QDateTime>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace arp {
namespace proto_page {
namespace {

const int kKindRole = Qt::UserRole + 1;
const int kIdRole = Qt::UserRole + 2;
const int kKindModule = 0;
const int kKindPort = 1;

// 模块的排列：前置规约在最前（端口都在它下面），其余照 NS3000 报文监视的顺序。
const MonitorModule kModuleOrder[] = {kModuleFrontProtocol, kModuleServer,       kModuleRealtimeDb,
                                      kModuleClient,        kModuleOnlineDbEdit, kModuleWfKeyComm};

QIcon lampIcon(PortLink link, int side) {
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

MonitorPortTree::MonitorPortTree(QWidget *parent) : QWidget(parent), m_directory(nullptr) {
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
    for (QMap<qint64, QTreeWidgetItem *>::const_iterator it = m_portItems.constBegin();
         it != m_portItems.constEnd(); ++it) {
        refreshPortItem(it.value());
    }
}

/* 端口按编号排在前置规约下面。 */
QTreeWidgetItem *MonitorPortTree::portItem(qint64 portId) {
    QTreeWidgetItem *item = m_portItems.value(portId, nullptr);
    if (item != nullptr) {
        return item;
    }
    QTreeWidgetItem *front = m_moduleItems.at(kModuleFrontProtocol);
    int row = 0;
    while (row < front->childCount() && front->child(row)->data(0, kIdRole).toLongLong() < portId) {
        ++row;
    }
    item = new QTreeWidgetItem;
    item->setData(0, kKindRole, kKindPort);
    item->setData(0, kIdRole, portId);
    front->insertChild(row, item);
    m_portItems.insert(portId, item);
    return item;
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
        if (record.endpoint.portId >= 0) {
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
        if (portIds.at(i) >= 0) {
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

/* 端口一行：状态灯、端口名；第二列写收发条数，断开时写断了多久。悬停看全部。 */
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
    const QString label = ProtoPageUi::portLabel(portId, m_directory);
    item->setIcon(0, lampIcon(info.link, m_tree->fontMetrics().height()));
    item->setText(0, label);
    item->setText(1, status);
    QString tip = label + QLatin1Char('\n') + countsText(received, sent);
    if (counts.errors > 0) {
        tip += QLatin1Char('\n') + tr("解析失败 %1").arg(counts.errors);
    }
    if (info.link != PortLink::Unknown) {
        tip += QLatin1Char('\n') + (info.link == PortLink::Up ? tr("通") : status);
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
}

QSet<qint64> MonitorPortTree::selectedPorts() const {
    QSet<qint64> ports;
    const QList<QTreeWidgetItem *> items = m_tree->selectedItems();
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i)->data(0, kKindRole).toInt() == kKindPort) {
            ports.insert(items.at(i)->data(0, kIdRole).toLongLong());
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
