#include "arp/commcfg/register_studio.h"

#include "arp/studio/config_page.h"
#include "arp/studio/drag_mime.h"
#include "arp/studio/modbus_rule_editor.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_form.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/ui/icons.h"
#include "arp/ui/metrics.h"
#include "arp/ui/text_role.h"
#include "arp/ui/widgets.h"

#include "arp/commcfg/comm_tree_editor.h"
#include "arp/commcfg/comm_validator.h"

#include "comm_conventions.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDropEvent>
#include <QFormLayout>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMimeData>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QWindow>

#include <cstddef>
#include <memory>

namespace arp {
namespace commcfg {

namespace {

using arp::studio::RecordFormSpec;
using arp::studio::RecordGridSpec;
using arp::studio::RecordPage;
using arp::studio::StudioContext;
using arp::studio::StudioStore;

QString trComm(const char *text) {
    return QCoreApplication::translate("arp::commcfg::CommSection", text);
}

QString moduleName() {
    return trComm("通讯组态");
}

QString keyOf(const QString &pageKey) {
    return pageKey.section(QLatin1Char(':'), 1);
}

QString cellOf(const StudioStore *store, const QString &table, const QString &key, const char *column) {
    const arp::studio::TableDef *def = arp::studio::findTable(table);
    const int row = def == nullptr ? -1 : store->findRow(table, def->primaryKey, key);
    return row < 0 ? QString() : store->cell(table, row, QLatin1String(column));
}

/* 节点名只写名称，不带编号（用户 2026-11-17「无需显示序号」）；没有名称时才用编号。 */
QString caption(const QString &name, const QString &id) {
    return name.trimmed().isEmpty() ? id : name.trimmed();
}

// 通讯组态树的撤销栈：每个组态环境一份，导航树的增删、挂接和端口页的规约参数共用。
QUndoStack *commUndoStack(StudioContext *context) {
    QUndoStack *stack = context->findChild<QUndoStack *>(QStringLiteral("commcfg.undo"));
    if (stack == nullptr) {
        stack = new QUndoStack(context);
        stack->setObjectName(QStringLiteral("commcfg.undo"));
    }
    return stack;
}

// 拖放：树里的装置、调度通道、主机转发拖到端口上挂接。数据是「unit:<UNITID>」「dd:<DIAODUID>」「host:<ID>」。
const char kCommItemMime[] = "application/x-arp-comm-item";

/* 端口的种类统一写 COM、ETH、CAN（用户 2026-11-25「统一使用 CAN COM
 * ETH」），不再混用串口、网卡、网口、CAN 口。 */
QString portKindName(PortKind kind) {
    switch (kind) {
        case PortKind::Serial:
            return QStringLiteral("COM");
        case PortKind::Network:
            return QStringLiteral("ETH");
        case PortKind::Can:
            return QStringLiteral("CAN");
        default:
            return trComm("端口");
    }
}

QString protocolName(const StudioStore *store, const QString &protocolId) {
    const int row = store->findRow(QStringLiteral("PROTOCOLS"), QStringLiteral("PROTOCOLID"), protocolId);
    return row < 0 ? trComm("未选规约") : store->cell(QStringLiteral("PROTOCOLS"), row, QStringLiteral("PROTOCOLNAME"));
}

/* 端口的短名：种类加板内序号（COM1、ETH2、CAN3）。 */
QString portShortName(const StudioStore *store, PortKind kind, const QString &portId) {
    return portKindName(kind) +
           cellOf(store, QStringLiteral("CFGCOMMPORT"), portId, "PORTINSECTID").trimmed();
}

/* 端口自己起的名字：没起、或者去掉空白后就是短名（不分大小写）时为空，免得写成「COM1 COM1」。 */
QString portCustomName(const StudioStore *store, PortKind kind, const QString &portId) {
    const QString name = cellOf(store, QStringLiteral("CFGCOMMPORT"), portId, "PORTNAME").trimmed();
    QString compact = name;
    compact.remove(QLatin1Char(' '));
    return compact.compare(portShortName(store, kind, portId), Qt::CaseInsensitive) == 0 ? QString()
                                                                                         : name;
}

/* 端口页标题、列表里的端口一列：COM1；起了别的名字时 ETH2 · 110kV保护。 */
QString portTitle(const StudioStore *store, PortKind kind, const QString &portId) {
    const QString custom = portCustomName(store, kind, portId);
    return custom.isEmpty() ? portShortName(store, kind, portId)
                            : trComm("%1 · %2").arg(portShortName(store, kind, portId), custom);
}

/* 一个逻辑通讯节点（主备物理机共用
 * NODEALIAID）的名字：各物理机写的别名都一样时用别名，否则把各台的名称用「/」连起来（示例前置 1 /
 * 示例前置 2）。 */
QString commNodeCaption(const StudioStore *store, const QString &alias) {
    const QString nodes = QStringLiteral("RTNODEINFO");
    QStringList names;
    QStringList aliasNames;
    for (int r = 0; r < store->rowCount(nodes); ++r) {
        if (!arp::studio::isCommNodeType(store->cell(nodes, r, QStringLiteral("NODETYPE"))) ||
            !arp::studio::sameKey(store->cell(nodes, r, QStringLiteral("NODEALIAID")), alias)) {
            continue;
        }
        const QString name = store->cell(nodes, r, QStringLiteral("NODENAME")).trimmed();
        const QString aliasName = store->cell(nodes, r, QStringLiteral("NODEALIANAME")).trimmed();
        if (!name.isEmpty()) {
            names.append(name);
        }
        if (!aliasName.isEmpty() && !aliasNames.contains(aliasName)) {
            aliasNames.append(aliasName);
        }
    }
    if (aliasNames.size() == 1) {
        return aliasNames.first();
    }
    return names.isEmpty() ? trComm("逻辑节点 %1").arg(alias) : names.join(QStringLiteral(" / "));
}

/* 规约目录：PROTOCOLS 的规约号与名称。 */
QVector<arp::studio::ParamChoice> protocolChoices(const StudioStore *store) {
    QVector<arp::studio::ParamChoice> choices;
    for (int i = 0; i < store->rowCount(QStringLiteral("PROTOCOLS")); ++i) {
        choices.append(arp::studio::ParamChoice{
            store->cell(QStringLiteral("PROTOCOLS"), i, QStringLiteral("PROTOCOLID")),
            store->cell(QStringLiteral("PROTOCOLS"), i, QStringLiteral("PROTOCOLNAME"))});
    }
    return choices;
}

QVector<arp::studio::ParamChoice> yesNoChoices() {
    QVector<arp::studio::ParamChoice> choices;
    choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("否")});
    choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("是")});
    return choices;
}

/*
 * 批量添加转发信号（对齐 NS3000 的转发表批量编辑）：厂站 → 间隔 → 装置 → 遥测、遥信、遥控、遥脉 →
 * 点，勾选多个，可按名称或点号筛选、全选。确定后按转发表现有最大调度序号往下编，一次撤销。
 */
class BatchForwardDialog : public QDialog {
public:
    BatchForwardDialog(const StudioStore *store, QWidget *parent)
        : QDialog(parent), m_tree(new QTreeWidget(this)), m_filter(new QLineEdit(this)) {
        setObjectName(QStringLiteral("comm.batchForward"));
        setWindowTitle(trComm("批量添加转发信号"));
        m_tree->setHeaderHidden(true);
        m_tree->setUniformRowHeights(true);
        m_filter->setPlaceholderText(trComm("搜索点名或点号"));
        m_filter->setClearButtonEnabled(true);
        connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
            arp::ui::TreeFilter::apply(m_tree, text.trimmed());
        });
        fill(store);
        QPushButton *all = new QPushButton(trComm("全选"), this);
        QPushButton *none = new QPushButton(trComm("取消全部"), this);
        connect(all, &QPushButton::clicked, this, [this]() { setAll(Qt::Checked); });
        connect(none, &QPushButton::clicked, this, [this]() { setAll(Qt::Unchecked); });
        QHBoxLayout *top = new QHBoxLayout;
        top->addWidget(m_filter, 1);
        top->addWidget(all);
        top->addWidget(none);
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        buttons->addButton(trComm("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(trComm("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->addLayout(top);
        root->addWidget(m_tree, 1);
        root->addWidget(buttons);
        const QFontMetrics metrics(font());
        QSize size(metrics.averageCharWidth() * 60, metrics.height() * 24);
        const QScreen *screen = nullptr;
        if (parentWidget() != nullptr) {
            if (const QWidget *topWin = parentWidget()->window()) {
                if (topWin->windowHandle() != nullptr) {
                    screen = topWin->windowHandle()->screen();
                }
            }
            if (screen == nullptr) {
                screen = QGuiApplication::screenAt(
                    parentWidget()->mapToGlobal(parentWidget()->rect().center()));
            }
        }
        if (screen == nullptr) {
            screen = QGuiApplication::primaryScreen();
        }
        if (screen != nullptr) {
            size = size.boundedTo(screen->availableGeometry().size() * 9 / 10);
        }
        const QWidget *host = parentWidget() != nullptr ? parentWidget()->window() : nullptr;
        if (host != nullptr && host->isVisible() && host->width() > 0 && host->height() > 0) {
            size = size.boundedTo(host->size() * 9 / 10);
        }
        resize(size);
    }

    QList<QPair<QString, QString> > picked() const {
        QList<QPair<QString, QString> > result;
        QTreeWidgetItemIterator it(m_tree);
        for (; *it != nullptr; ++it) {
            if ((*it)->childCount() == 0 && (*it)->checkState(0) == Qt::Checked &&
                !(*it)->data(0, Qt::UserRole).toString().isEmpty()) {
                result.append(qMakePair((*it)->data(0, Qt::UserRole).toString(),
                                        (*it)->data(0, Qt::UserRole + 1).toString()));
            }
        }
        return result;
    }

private:
    void setAll(Qt::CheckState state) {
        QTreeWidgetItemIterator it(m_tree);
        for (; *it != nullptr; ++it) {
            if ((*it)->childCount() == 0 && !(*it)->isHidden()) {
                (*it)->setCheckState(0, state);
            }
        }
    }

    void fill(const StudioStore *store) {
        struct Kind {
            const char *table;
            const char *key;
            const char *name;
            const char *title;
        };
        static const Kind kKinds[] = {{"RTANALOG", "YCSIGNALID", "YCSIGNALNAME",
                                       QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥测")},
                                      {"RTDIGITAL", "YXSIGNALID", "YXSIGNALNAME",
                                       QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥信")},
                                      {"RTCONTROL", "CTRLSIGNALID", "CTRLSIGNALNAME",
                                       QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥控")},
                                      {"RTPOWER", "YMSIGNALID", "YMSIGNALNAME",
                                       QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥脉")},
                                      {"ARPSET", "YSSIGNALID", "YSSIGNALNAME",
                                       QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥设")}};
        QHash<QString, QTreeWidgetItem *> groups;
        const auto node = [this, &groups](QTreeWidgetItem *parent, const QString &key,
                                          const QString &text) {
            QTreeWidgetItem *item = groups.value(key, nullptr);
            if (item == nullptr) {
                item =
                    parent == nullptr ? new QTreeWidgetItem(m_tree) : new QTreeWidgetItem(parent);
                item->setText(0, text);
                groups.insert(key, item);
            }
            return item;
        };
        for (size_t k = 0; k < sizeof(kKinds) / sizeof(kKinds[0]); ++k) {
            const QString table = QLatin1String(kKinds[k].table);
            for (int r = 0; r < store->rowCount(table); ++r) {
                const QString site = store->cell(table, r, QStringLiteral("SITEID"));
                const QString bay = store->cell(table, r, QStringLiteral("BAYID"));
                const QString unit = store->cell(table, r, QStringLiteral("UNITID"));
                QTreeWidgetItem *siteItem =
                    node(nullptr, QStringLiteral("s") + site,
                         caption(cellOf(store, QStringLiteral("CFGSITE"), site, "SITENAME"), site));
                QTreeWidgetItem *bayItem =
                    node(siteItem, QStringLiteral("b%1:%2").arg(site, bay),
                         caption(cellOf(store, QStringLiteral("CFGBAY"), bay, "BAYNAME"),
                                 bay.trimmed().isEmpty() ? trComm("未归属间隔") : bay));
                QTreeWidgetItem *unitItem = node(
                    bayItem, QStringLiteral("u%1:%2:%3").arg(site, bay, unit),
                    caption(cellOf(store, QStringLiteral("RTUNITINFO"), unit, "UNITNAME"), unit));
                QTreeWidgetItem *kindItem =
                    node(unitItem, QStringLiteral("k%1:%2:%3:%4").arg(site, bay, unit, table),
                         trComm(kKinds[k].title));
                const QString id = store->cell(table, r, QLatin1String(kKinds[k].key));
                QTreeWidgetItem *point = new QTreeWidgetItem(kindItem);
                point->setText(0, QStringLiteral("%1  %2").arg(
                                      id, store->cell(table, r, QLatin1String(kKinds[k].name))));
                point->setFlags(point->flags() | Qt::ItemIsUserCheckable);
                point->setCheckState(0, Qt::Unchecked);
                point->setData(0, Qt::UserRole, table);
                point->setData(0, Qt::UserRole + 1, id);
            }
        }
        m_tree->expandToDepth(1);
    }

    QTreeWidget *m_tree;
    QLineEdit *m_filter;
};

/* 采集口的完整展示名：逻辑通讯节点 / 板卡 / 端口 · 规约，用于挂载与改挂选择框。 */
QString acquisitionPortLabel(StudioStore *store, const QString &portId) {
    CommTreeEditor editor(store, nullptr);
    const QString table = QStringLiteral("CFGCOMMPORT");
    const QString alias = cellOf(store, table, portId, "NODEALIAID").trimmed();
    const QString sectId = cellOf(store, table, portId, "SECTID").trimmed();
    const QString board = cellOf(store, QStringLiteral("CFGSECTION"), sectId, "SECTNAME").trimmed();
    const QString protocol =
        protocolName(store, cellOf(store, table, portId, "PORTPROTOCOLID"));
    const QString portText =
        trComm("%1 · %2").arg(portTitle(store, editor.portKind(portId), portId), protocol);
    QStringList parts;
    if (!alias.isEmpty()) {
        parts << commNodeCaption(store, alias);
    }
    if (!board.isEmpty()) {
        parts << board;
    }
    parts << portText;
    return parts.join(QStringLiteral(" / "));
}

/* 采集口批量挂装置（支持未挂装置新挂，也支持从别的采集口一键改挂）：可按关键字、间隔、是否仅看未挂筛选。 */
class MountUnitsDialog : public QDialog {
public:
    MountUnitsDialog(StudioStore *store, const QString &targetPortId, QWidget *parent)
        : QDialog(parent),
          m_filter(new QLineEdit(this)),
          m_bay(new QComboBox(this)),
          m_onlyUnmounted(new QCheckBox(trComm("仅显示未挂端口的装置"), this)),
          m_list(new QListWidget(this)) {
        setObjectName(QStringLiteral("comm.mountUnits"));
        setWindowTitle(trComm("挂装置"));
        m_filter->setPlaceholderText(trComm("搜索装置名称"));
        m_filter->setClearButtonEnabled(true);
        m_bay->addItem(trComm("全部间隔"), QStringLiteral("*"));
        CommTreeEditor editor(store, nullptr);
        QStringList bays;
        int unmountedCount = 0;
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            const QString unitId = store->primaryKeyOf(QStringLiteral("RTUNITINFO"), r);
            const QString curPort = editor.portOfUnit(r);
            if (curPort == targetPortId) {
                continue;
            }
            Candidate item;
            item.unitId = unitId;
            item.name = caption(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITNAME")),
                                unitId);
            item.bayId = store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("BAYID")).trimmed();
            item.unmounted = curPort.isEmpty();
            if (item.unmounted) {
                ++unmountedCount;
                item.portHint = trComm("未挂端口");
            } else {
                item.portHint = trComm("当前：%1").arg(acquisitionPortLabel(store, curPort));
            }
            m_candidates.append(item);
            if (!bays.contains(item.bayId)) {
                bays.append(item.bayId);
                m_bay->addItem(
                    item.bayId.isEmpty() || item.bayId == QLatin1String("0")
                        ? trComm("未归属间隔")
                        : caption(cellOf(store, QStringLiteral("CFGBAY"), item.bayId, "BAYNAME"),
                                  item.bayId),
                    item.bayId);
            }
        }
        // 有未挂装置时默认优先看未挂装置；全部都已挂载时默认展开全站装置，方便一键改挂到新端口。
        m_onlyUnmounted->setChecked(unmountedCount > 0);
        connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &) { refill(); });
        connect(m_bay, static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged), this,
                [this](int) { refill(); });
        connect(m_onlyUnmounted, &QCheckBox::toggled, this, [this](bool) { refill(); });
        QPushButton *all = new QPushButton(trComm("全选"), this);
        QPushButton *none = new QPushButton(trComm("取消全部"), this);
        connect(all, &QPushButton::clicked, this, [this]() { setAll(Qt::Checked); });
        connect(none, &QPushButton::clicked, this, [this]() { setAll(Qt::Unchecked); });
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        buttons->addButton(trComm("确定"), QDialogButtonBox::AcceptRole);
        buttons->addButton(trComm("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QHBoxLayout *searchRow = new QHBoxLayout;
        searchRow->addWidget(m_filter, 1);
        searchRow->addWidget(all);
        searchRow->addWidget(none);
        QFormLayout *form = new QFormLayout;
        form->addRow(trComm("间隔"), m_bay);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->addLayout(searchRow);
        root->addLayout(form);
        root->addWidget(m_onlyUnmounted);
        root->addWidget(m_list, 1);
        root->addWidget(buttons);
        const QFontMetrics metrics(font());
        resize(metrics.averageCharWidth() * 58, metrics.height() * 22);
        refill();
    }

    QStringList picked() const {
        QStringList ids;
        for (int i = 0; i < m_list->count(); ++i) {
            if (m_list->item(i)->checkState() == Qt::Checked) {
                ids.append(m_list->item(i)->data(Qt::UserRole).toString());
            }
        }
        return ids;
    }

private:
    struct Candidate {
        QString unitId;
        QString name;
        QString bayId;
        QString portHint;
        bool unmounted = true;
    };

    void setAll(Qt::CheckState state) {
        for (int i = 0; i < m_list->count(); ++i) {
            m_list->item(i)->setCheckState(state);
        }
    }

    void refill() {
        const QString bay = m_bay->currentData().toString();
        const QString needle = m_filter->text().trimmed();
        const bool onlyUnmounted = m_onlyUnmounted->isChecked();
        const QStringList checkedList = picked();
        QSet<QString> prevChecked;
        for (int i = 0; i < checkedList.size(); ++i) {
            prevChecked.insert(checkedList.at(i));
        }
        m_list->clear();
        for (int i = 0; i < m_candidates.size(); ++i) {
            const Candidate &c = m_candidates.at(i);
            if (onlyUnmounted && !c.unmounted) {
                continue;
            }
            if (bay != QLatin1String("*") && c.bayId != bay) {
                continue;
            }
            if (!needle.isEmpty() && !c.name.contains(needle, Qt::CaseInsensitive) &&
                !c.portHint.contains(needle, Qt::CaseInsensitive)) {
                continue;
            }
            QListWidgetItem *item = new QListWidgetItem(
                trComm("%1（%2）").arg(c.name, c.portHint), m_list);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
            item->setCheckState(prevChecked.contains(c.unitId) ? Qt::Checked : Qt::Unchecked);
            item->setData(Qt::UserRole, c.unitId);
        }
    }

    QVector<Candidate> m_candidates;
    QLineEdit *m_filter;
    QComboBox *m_bay;
    QCheckBox *m_onlyUnmounted;
    QListWidget *m_list;
};

/* 为单台装置选择要挂载（或改挂）的目标采集口。 */
class PickPortDialog : public QDialog {
public:
    PickPortDialog(StudioStore *store, const QString &currentPortId, const QString &title,
                   QWidget *parent)
        : QDialog(parent), m_list(new QListWidget(this)) {
        setObjectName(QStringLiteral("comm.pickPort"));
        setWindowTitle(title);
        CommTreeEditor editor(store, nullptr);
        const QStringList ports = editor.acquisitionPorts();
        for (int i = 0; i < ports.size(); ++i) {
            const QString &portId = ports.at(i);
            if (portId == currentPortId) {
                continue;
            }
            const int count = editor.unitsOfPort(portId).size();
            QListWidgetItem *item = new QListWidgetItem(
                trComm("%1（已挂 %2 台装置）").arg(acquisitionPortLabel(store, portId)).arg(count),
                m_list);
            item->setData(Qt::UserRole, portId);
        }
        if (m_list->count() > 0) {
            m_list->setCurrentRow(0);
        }
        connect(m_list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *) { accept(); });
        QDialogButtonBox *buttons = new QDialogButtonBox(this);
        QPushButton *okButton = buttons->addButton(trComm("确定"), QDialogButtonBox::AcceptRole);
        okButton->setEnabled(m_list->count() > 0);
        buttons->addButton(trComm("取消"), QDialogButtonBox::RejectRole);
        connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        QVBoxLayout *root = new QVBoxLayout(this);
        root->addWidget(m_list, 1);
        root->addWidget(buttons);
        const QFontMetrics metrics(font());
        resize(metrics.averageCharWidth() * 54, metrics.height() * 16);
    }

    QString pickedPortId() const {
        const QListWidgetItem *item = m_list->currentItem();
        return item == nullptr ? QString() : item->data(Qt::UserRole).toString();
    }

private:
    QListWidget *m_list;
};

/* 一个调度通道或主机转发挂在哪个端口（树、页上显示用）；没挂时为空。 */
QString mountedPortTitle(StudioStore *store, bool dispatch, const QString &id) {
    CommTreeEditor editor(store, nullptr);
    for (int i = 0; i < store->rowCount(QStringLiteral("CFGCOMMPORT")); ++i) {
        const QString portId = store->primaryKeyOf(QStringLiteral("CFGCOMMPORT"), i);
        const QStringList mounted =
            dispatch ? editor.dispatchesOfPort(portId) : editor.hostsOfPort(portId);
        if (mounted.contains(id)) {
            const QString protocol = protocolName(
                store, cellOf(store, QStringLiteral("CFGCOMMPORT"), portId, "PORTPROTOCOLID"));
            return trComm("%1 · %2 · 监控")
                .arg(portTitle(store, editor.portKind(portId), portId), protocol);
        }
    }
    return QString();
}

/* 调度通道、主机转发的表单：规约是规约目录下拉，是否启用这类是否 /
 * 是；挂接列只读（改挂接用树上的拖放），挂接端口写在说明里。 */
void tuneUpstreamForm(const StudioStore *store, QVector<arp::studio::ParamSpec> *params,
                      const QStringList &mountColumns, const QString &mountedPort) {
    for (int i = 0; i < params->size(); ++i) {
        arp::studio::ParamSpec &spec = (*params)[i];
        if (spec.column == QLatin1String("PROTOCOLID")) {
            spec.kind = arp::studio::ParamKind::Choice;
            spec.choices = protocolChoices(store);
            spec.label = trComm("规约");
        } else if (spec.column == QLatin1String("ISUSED") ||
                   spec.column == QLatin1String("IFFROMHT") ||
                   spec.column == QLatin1String("CHECKYKLOCK")) {
            spec.kind = arp::studio::ParamKind::Choice;
            spec.choices = yesNoChoices();
        } else if (spec.column == QLatin1String("FILTERYXSTATE")) {
            spec.kind = arp::studio::ParamKind::Choice;
            spec.choices.clear();
            spec.choices.append(
                arp::studio::ParamChoice{QStringLiteral("0"), trComm("分位（0）允许")});
            spec.choices.append(
                arp::studio::ParamChoice{QStringLiteral("1"), trComm("合位（1）允许")});
        } else if (spec.column == QLatin1String("NODEALIAID") ||
                   mountColumns.contains(spec.column)) {
            spec.readOnly = true;
            spec.note = mountedPort.isEmpty()
                            ? trComm("未挂端口（在通讯组态树上拖到监控口）")
                            : trComm("挂在 %1（在通讯组态树上拖动改挂接）").arg(mountedPort);
        }
    }
}

class CommNavigator : public arp::studio::NavigatorTree {
public:
    CommNavigator(StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context), m_editor(context->store(), commUndoStack(context)) {
        setObjectName(QStringLiteral("nav.comm"));
        connect(context->store(), &StudioStore::changed, this, [this]() { rebuild(); });
        connect(this, &arp::studio::NavigatorTree::contextMenuRequested, this,
                [this](QTreeWidgetItem *item, const QPoint &pos) { showMenu(item, pos); });
        tree()->setDragEnabled(true);
        tree()->viewport()->setAcceptDrops(true);
        tree()->viewport()->installEventFilter(this);
        rebuild();
        for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
            tree()->topLevelItem(i)->setExpanded(true);
        }
    }

    QUndoStack *undoStack() const { return commUndoStack(m_context); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (watched != tree()->viewport()) {
            return NavigatorTree::eventFilter(watched, event);
        }
        if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove) {
            QDropEvent *drop = static_cast<QDropEvent *>(event);
            const bool hasMime = drop->mimeData()->hasFormat(QLatin1String(kCommItemMime));
            const QTreeWidgetItem *target = tree()->itemAt(drop->pos());
            const QString data = hasMime
                                     ? QString::fromUtf8(drop->mimeData()->data(QLatin1String(kCommItemMime)))
                                     : QString();
            const bool toPort = hasMime && !portOfItem(target).isEmpty();
            const bool toUnmount =
                hasMime && data.startsWith(QLatin1String("unit:")) && isLooseUnitsItem(target);
            (toPort || toUnmount) ? drop->acceptProposedAction() : drop->ignore();
            return true;
        }
        if (event->type() == QEvent::Drop) {
            QDropEvent *drop = static_cast<QDropEvent *>(event);
            const QTreeWidgetItem *target = tree()->itemAt(drop->pos());
            const QString portId = portOfItem(target);
            const QString data = QString::fromUtf8(drop->mimeData()->data(QLatin1String(kCommItemMime)));
            if (!portId.isEmpty()) {
                mountOnPort(data, portId);
                drop->acceptProposedAction();
            } else if (data.startsWith(QLatin1String("unit:")) && isLooseUnitsItem(target)) {
                QString error;
                run(m_editor.unmountUnit(data.section(QLatin1Char(':'), 1), &error), error);
                drop->acceptProposedAction();
            }
            return true;
        }
        return NavigatorTree::eventFilter(watched, event);
    }

private:
    static QString portOfItem(const QTreeWidgetItem *item) {
        const QString key = nodeKeyOf(item);
        return key.startsWith(QLatin1String("comm.portnode:")) ? key.section(QLatin1Char(':'), 1) : QString();
    }

    static bool isLooseUnitsItem(const QTreeWidgetItem *item) {
        return nodeKeyOf(item) == QLatin1String("comm.root.units");
    }

    void report(const QString &text) {
        m_context->report(arp::studio::MessageLevel::Warning, moduleName(), text);
    }

    void mountOnPort(const QString &data, const QString &portId) {
        QString error;
        const QString id = data.section(QLatin1Char(':'), 1);
        bool ok = true;
        if (data.startsWith(QLatin1String("unit:"))) {
            ok = m_editor.mountUnit(id, portId, &error);
        } else if (data.startsWith(QLatin1String("dd:"))) {
            ok = m_editor.mountDispatch(id, portId, &error);
        } else if (data.startsWith(QLatin1String("host:"))) {
            ok = m_editor.mountHost(id, portId, &error);
        }
        if (!ok) {
            report(error);
        }
    }

    QTreeWidgetItem *addLeaf(QTreeWidgetItem *parent, const QString &text, const QString &pageKey,
                             const QString &nodeKey, const QString &dragData) {
        QTreeWidgetItem *item = addNode(parent, text, pageKey, nodeKey);
        setDragData(item, QLatin1String(kCommItemMime), dragData.toUtf8());
        return item;
    }

    /* 挂在端口下的装置双击打开装置页；还没挂端口的装置在这里只用来拖到端口上挂接（用户
     * 2026-11-25），不打开装置页：四遥点表和装置的详细参数到数据库组态里看、改。 */
    void addUnit(QTreeWidgetItem *parent, const QString &unitId, const QString &portId) {
        addLeaf(
            parent,
            caption(cellOf(m_context->store(), QStringLiteral("RTUNITINFO"), unitId, "UNITNAME"),
                    unitId),
            portId.isEmpty() ? QString() : QStringLiteral("db.unit:") + unitId,
            QStringLiteral("comm.unit:%1:%2").arg(portId, unitId),
            QStringLiteral("unit:") + unitId);
    }

    void addDispatch(QTreeWidgetItem *parent, const QString &id) {
        addLeaf(parent, trComm("调度 %1").arg(caption(cellOf(m_context->store(), QStringLiteral("CFGDIAODU"), id, "RES"), id)),
                QStringLiteral("comm.dd:") + id, QStringLiteral("comm.ddnode:") + id, QStringLiteral("dd:") + id);
    }

    void addHost(QTreeWidgetItem *parent, const QString &id) {
        addLeaf(parent,
                trComm("主机转发 %1").arg(caption(cellOf(m_context->store(), QStringLiteral("CFGHOST"), id, "HOSTPORTDESCRIPTION"), id)),
                QStringLiteral("comm.host:") + id, QStringLiteral("comm.hostnode:") + id, QStringLiteral("host:") + id);
    }

    /* 树上的端口：COM1 · IEC 103 · 采集；起了别的名字时 ETH2 110kV保护 · IEC 104 ·
     * 监控。全文写进悬停提示。 */
    void addPort(QTreeWidgetItem *parent, const QString &portId) {
        const StudioStore *store = m_context->store();
        const QString table = QStringLiteral("CFGCOMMPORT");
        const PortKind kind = m_editor.portKind(portId);
        const bool monitoring = m_editor.portUse(portId) == PortUse::Monitoring;
        const QString shortName = portShortName(store, kind, portId);
        const QString custom = portCustomName(store, kind, portId);
        const QString protocol =
            protocolName(store, cellOf(store, table, portId, "PORTPROTOCOLID"));
        const QString use = monitoring ? trComm("监控") : trComm("采集");
        const QString text = custom.isEmpty()
                                 ? trComm("%1 · %2 · %3").arg(shortName, protocol, use)
                                 : trComm("%1 %2 · %3 · %4").arg(shortName, custom, protocol, use);
        QTreeWidgetItem *port = addNode(parent, text, QStringLiteral("comm.port:") + portId,
                                        QStringLiteral("comm.portnode:") + portId);
        const QString board = cellOf(store, QStringLiteral("CFGSECTION"),
                                     cellOf(store, table, portId, "SECTID"), "SECTNAME");
        port->setToolTip(0, board.isEmpty() ? text : trComm("%1\n板卡 %2").arg(text, board));
        const QStringList units = m_editor.unitsOfPort(portId);
        for (int i = 0; i < units.size(); ++i) {
            addUnit(port, units.at(i), portId);
        }
        const QStringList dispatches = m_editor.dispatchesOfPort(portId);
        for (int i = 0; i < dispatches.size(); ++i) {
            addDispatch(port, dispatches.at(i));
        }
        const QStringList hosts = m_editor.hostsOfPort(portId);
        for (int i = 0; i < hosts.size(); ++i) {
            addHost(port, hosts.at(i));
        }
    }

    void rebuild() {
        const StudioStore *store = m_context->store();
        beginRebuild();
        QTreeWidgetItem *root = addNode(nullptr, trComm("通讯节点"), QString(), QStringLiteral("comm.root.nodes"));
        // 一个逻辑通讯节点一项（主备物理机合一），只有通讯类节点；站内服务器、客户端等在网络配置里。
        const QStringList aliases = m_editor.nodeAliases();
        if (aliases.isEmpty()) {
            addNode(root,
                    trComm("还没有通讯节点：在「数据库组态 → "
                           "网络配置」里添加前置机、远动工作站、总控或规约转换器"),
                    QString(), QStringLiteral("comm.empty"));
        }
        for (int n = 0; n < aliases.size(); ++n) {
            QTreeWidgetItem *node = addNode(root, commNodeCaption(store, aliases.at(n)),
                                            QStringLiteral("comm.node:") + aliases.at(n),
                                            QStringLiteral("comm.alias:") + aliases.at(n));
            const QStringList boards = m_editor.boardsOfNode(aliases.at(n));
            for (int b = 0; b < boards.size(); ++b) {
                QTreeWidgetItem *board = addNode(
                    node, trComm("板卡 %1").arg(cellOf(store, QStringLiteral("CFGSECTION"), boards.at(b), "SECTNAME")),
                    QStringLiteral("comm.board:") + boards.at(b), QStringLiteral("comm.boardnode:") + boards.at(b));
                const QStringList ports = m_editor.portsOfBoard(boards.at(b));
                for (int p = 0; p < ports.size(); ++p) {
                    addPort(board, ports.at(p));
                }
            }
        }
        QTreeWidgetItem *loosePorts = addNode(nullptr, trComm("未归板卡的端口"), QString(), QStringLiteral("comm.root.ports"));
        const QStringList ports = m_editor.portsWithoutBoard();
        for (int i = 0; i < ports.size(); ++i) {
            addPort(loosePorts, ports.at(i));
        }
        QTreeWidgetItem *looseUnits = addNode(nullptr, trComm("未挂端口的装置"), QString(), QStringLiteral("comm.root.units"));
        const QStringList units = m_editor.unitsWithoutPort();
        for (int i = 0; i < units.size(); ++i) {
            addUnit(looseUnits, units.at(i), QString());
        }
        QTreeWidgetItem *looseUp = addNode(nullptr, trComm("未挂端口的调度与主机转发"), QString(), QStringLiteral("comm.root.up"));
        const QStringList dispatches = m_editor.dispatchesWithoutPort();
        for (int i = 0; i < dispatches.size(); ++i) {
            addDispatch(looseUp, dispatches.at(i));
        }
        const QStringList hosts = m_editor.hostsWithoutPort();
        for (int i = 0; i < hosts.size(); ++i) {
            addHost(looseUp, hosts.at(i));
        }
        endRebuild();
    }

    void run(bool ok, const QString &error) {
        if (!ok) {
            report(error);
        }
    }

    void addBoardActions(QMenu *menu, const QString &alias) {
        QMenu *models = menu->addMenu(trComm("增加板卡"));
        const StudioStore *store = m_context->store();
        const QString table = QStringLiteral("SECTMODEL");
        for (int i = 0; i < store->rowCount(table); ++i) {
            const QString id = store->primaryKeyOf(table, i);
            models->addAction(caption(store->cell(table, i, QStringLiteral("SECTTYPENAME")), id), [this, alias, id]() {
                QString error;
                run(!m_editor.addBoard(alias, id, &error).isEmpty(), error);
            });
        }
        models->setEnabled(!models->actions().isEmpty());
    }

    void addPortActions(QMenu *menu, const QString &sectId) {
        const PortKind kinds[] = {PortKind::Serial, PortKind::Network, PortKind::Can};
        for (int i = 0; i < 3; ++i) {
            const PortKind kind = kinds[i];
            menu->addAction(trComm("增加 %1").arg(portKindName(kind)), [this, sectId, kind]() {
                QString error;
                run(!m_editor.addPort(sectId, kind, &error).isEmpty(), error);
            });
        }
        menu->addAction(trComm("按型号补缺省端口"), [this, sectId]() {
            QString error;
            run(m_editor.addDefaultPorts(sectId, &error) >= 0, error);
        });
        menu->addAction(trComm("删除板卡…"), [this, sectId]() {
            const QString question = trComm("删除这块板卡和它的 %1 个端口？挂在上面的装置、调度通道和主机转发会卸下，不会删除。")
                                         .arg(m_editor.portsOfBoard(sectId).size());
            if (arp::ui::Notice::confirmAction(this, trComm("删除板卡"), question,
                                               trComm("删除"))) {
                QString error;
                run(m_editor.removeBoard(sectId, &error), error);
            }
        });
    }

    void addPortMenu(QMenu *menu, const QString &portId) {
        if (m_editor.portUse(portId) == PortUse::Acquisition) {
            // 只要站里还有没挂在本口上的装置（含未挂端口和挂在别的采集口上的），都可以挂入或改挂到本口。
            const int totalUnits = m_context->store()->rowCount(QStringLiteral("RTUNITINFO"));
            const int onThisPort = m_editor.unitsOfPort(portId).size();
            QAction *mount = menu->addAction(trComm("挂装置…"), [this, portId]() {
                MountUnitsDialog dialog(m_context->store(), portId, this);
                if (dialog.exec() == QDialog::Accepted && !dialog.picked().isEmpty()) {
                    QString error;
                    run(m_editor.mountUnits(dialog.picked(), portId, &error) >= 0, error);
                }
            });
            mount->setEnabled(totalUnits > onThisPort);
            menu->addAction(trComm("用作监控口（对上）"), [this, portId]() {
                QString error;
                run(m_editor.setPortUse(portId, PortUse::Monitoring, &error), error);
            });
        } else {
            menu->addAction(trComm("新建调度通道"), [this, portId]() {
                QString error;
                run(!m_editor.addDispatch(portId, &error).isEmpty(), error);
            });
            menu->addAction(trComm("新建主机转发"), [this, portId]() {
                QString error;
                run(!m_editor.addHost(portId, &error).isEmpty(), error);
            });
            menu->addAction(trComm("用作采集口（对下）"), [this, portId]() {
                QString error;
                run(m_editor.setPortUse(portId, PortUse::Acquisition, &error), error);
            });
        }
        menu->addAction(trComm("删除端口"), [this, portId]() {
            QString error;
            run(m_editor.removePort(portId, &error), error);
        });
    }

    void showMenu(QTreeWidgetItem *item, const QPoint &pos) {
        const QString key = nodeKeyOf(item);
        const QString id = key.section(QLatin1Char(':'), 1, 1);
        QMenu menu(this);
        const bool canEdit = m_context->canEdit();
        if (key.startsWith(QLatin1String("comm.alias:"))) {
            addBoardActions(&menu, id);
        } else if (key.startsWith(QLatin1String("comm.boardnode:"))) {
            addPortActions(&menu, id);
        } else if (key.startsWith(QLatin1String("comm.portnode:"))) {
            addPortMenu(&menu, id);
        } else if (key.startsWith(QLatin1String("comm.unit:"))) {
            const QString currentPort = id;
            const QString unitId = key.section(QLatin1Char(':'), 2);
            const QStringList acqPorts = m_editor.acquisitionPorts();
            const bool hasOtherPort =
                currentPort.isEmpty() ? !acqPorts.isEmpty() : acqPorts.size() > 1;
            const QString mountLabel =
                currentPort.isEmpty() ? trComm("挂载到端口…") : trComm("改挂到其他端口…");
            QAction *pickPort = menu.addAction(mountLabel, [this, unitId, currentPort, mountLabel]() {
                PickPortDialog dialog(m_context->store(), currentPort, mountLabel, this);
                if (dialog.exec() == QDialog::Accepted && !dialog.pickedPortId().isEmpty()) {
                    QString error;
                    run(m_editor.mountUnit(unitId, dialog.pickedPortId(), &error), error);
                }
            });
            pickPort->setEnabled(hasOtherPort);
            if (!currentPort.isEmpty()) {
                menu.addAction(trComm("从端口卸下"), [this, unitId]() {
                    QString error;
                    run(m_editor.unmountUnit(unitId, &error), error);
                });
            }
        }
        QUndoStack *undo = commUndoStack(m_context);
        if (!menu.actions().isEmpty()) {
            menu.addSeparator();
        }
        QAction *undoAction = menu.addAction(trComm("撤销 %1").arg(undo->undoText()), undo, SLOT(undo()));
        undoAction->setEnabled(undo->canUndo());
        QAction *redoAction = menu.addAction(trComm("重做 %1").arg(undo->redoText()), undo, SLOT(redo()));
        redoAction->setEnabled(undo->canRedo());
        for (int i = 0; i < menu.actions().size(); ++i) {
            menu.actions().at(i)->setEnabled(menu.actions().at(i)->isEnabled() && canEdit);
        }
        // 站控层设备（名称、IP、服务器类型）在网络配置里维护，通讯组态里不增删、不改；这里只给跳转，只读也能用。
        if (key == QLatin1String("comm.root.nodes") || key == QLatin1String("comm.empty")) {
            menu.addSeparator();
            menu.addAction(trComm("在网络配置中维护节点…"),
                           [this]() { m_context->requestOpen(QStringLiteral("db.network")); });
        } else if (key.startsWith(QLatin1String("comm.alias:"))) {
            menu.addSeparator();
            const QStringList machines = m_editor.machinesOfNode(id);
            if (machines.size() == 1) {
                const QString machine = machines.first();
                menu.addAction(trComm("在网络配置中维护节点…"), [this, machine]() {
                    m_context->requestOpen(QStringLiteral("db.network"),
                                           QStringLiteral("RTNODEINFO:") + machine);
                });
            } else {
                QMenu *maintain = menu.addMenu(trComm("在网络配置中维护节点"));
                for (int i = 0; i < machines.size(); ++i) {
                    const QString machine = machines.at(i);
                    maintain->addAction(
                        caption(cellOf(m_context->store(), QStringLiteral("RTNODEINFO"), machine,
                                       "NODENAME"),
                                machine),
                        [this, machine]() {
                            m_context->requestOpen(QStringLiteral("db.network"),
                                                   QStringLiteral("RTNODEINFO:") + machine);
                        });
                }
                maintain->addAction(trComm("网络配置…"), [this]() {
                    m_context->requestOpen(QStringLiteral("db.network"));
                });
            }
        } else if (key.startsWith(QLatin1String("comm.unit:"))) {
            const QString unitId = key.section(QLatin1Char(':'), 2);
            if (!unitId.isEmpty()) {
                menu.addSeparator();
                menu.addAction(trComm("打开装置配置页…"), [this, unitId]() {
                    m_context->requestOpen(QStringLiteral("db.unit:") + unitId);
                });
            }
        }
        menu.exec(pos);
    }

    StudioContext *m_context;
    CommTreeEditor m_editor;
};

class CommSection : public arp::studio::NavigatorSection {
public:
    QString title() const override { return trComm("通讯组态"); }
    QWidget *createWidget(StudioContext *context, QWidget *parent) override {
        return new CommNavigator(context, parent);
    }
    QString selectedPageKey(QWidget *widget) const override {
        arp::studio::NavigatorTree *tree = static_cast<arp::studio::NavigatorTree *>(widget);
        return tree == nullptr ? QString() : tree->selectedPageKey();
    }
    QUndoStack *undoStack(QWidget *widget) const override {
        CommNavigator *nav = static_cast<CommNavigator *>(widget);
        return nav == nullptr ? nullptr : nav->undoStack();
    }
};

/*
 * 通讯节点页（pageKey「comm.node:<NODEALIAID>」）：一个逻辑通讯节点（主备物理机共用的逻辑号合成一项），只看对上、
 * 对下的规约配置（用户 2026-11-25「通讯节点为对上对下规约配置使用」）。站控层设备的
 * IP、服务器类型、网卡状态不在这里改，在「数据库组态 →
 * 网络配置」里维护；板卡、端口、装置挂接、调度与主机转发的增删在通讯组态树的
 * 右键里做。各页签只读列出，双击打开对应的页。
 */
class CommNodePage : public arp::studio::ConfigPage {
public:
    CommNodePage(const QString &alias, StudioContext *context, QWidget *parent)
        : ConfigPage(parent),
          m_alias(alias),
          m_context(context),
          m_tabs(new QTabWidget(this)),
          m_editMachine(nullptr) {
        setObjectName(QStringLiteral("page.comm.node.") + alias);
        m_tabs->setObjectName(QStringLiteral("comm.node.tabs"));
        m_tabs->setTabPosition(QTabWidget::South);
        m_machines = addList(QStringLiteral("comm.node.machines"), trComm("关联主机"),
                             QStringList() << trComm("节点名称") << trComm("节点ID")
                                           << trComm("服务器类型") << trComm("主备属性")
                                           << trComm("A网IP") << trComm("B网IP") << trComm("C网IP"),
                             &m_editMachine, trComm("在网络配置中编辑"));
        m_boards = addList(QStringLiteral("comm.node.boards"), trComm("通讯板卡"),
                           QStringList() << trComm("板卡名称") << trComm("型号")
                                         << trComm("节点内序号") << trComm("端口数"));
        const QStringList portHeaders = QStringList()
                                        << trComm("端口") << trComm("类型") << trComm("板卡")
                                        << trComm("规约") << trComm("状态");
        m_acquisition = addList(QStringLiteral("comm.node.acquisition"), trComm("对下采集口"),
                                QStringList(portHeaders) << trComm("装置数"));
        m_monitoring = addList(QStringLiteral("comm.node.monitoring"), trComm("对上监控口"),
                               QStringList(portHeaders) << trComm("转发数"));
        m_dispatches = addList(QStringLiteral("comm.node.dispatches"), trComm("对上调度转发"),
                               QStringList() << trComm("名称") << trComm("调度号") << trComm("规约")
                                             << trComm("启用") << trComm("端口"));
        m_hostForwards =
            addList(QStringLiteral("comm.node.hostForwards"), trComm("对上主机转发"),
                    QStringList() << trComm("名称") << trComm("主机号") << trComm("规约")
                                  << trComm("启用") << trComm("端口"));
        QVBoxLayout *root = new QVBoxLayout(this);
        root->setContentsMargins(0, 0, 0, 0);
        root->addWidget(m_tabs, 1);
        // 网络配置只有总览一页（不给每台设备建页）：打开总览，选中这台设备。
        connect(m_editMachine, &QPushButton::clicked, this, [this]() {
            m_context->requestOpen(QStringLiteral("db.network"),
                                   objectAt(m_machines, m_machines.view->currentIndex()));
        });
        connect(context->store(), &StudioStore::changed, this, [this]() { reload(); });
        reload();
    }

    QString pageKey() const override { return QStringLiteral("comm.node:") + m_alias; }
    QString pageTitle() const override {
        return trComm("通讯节点 %1").arg(commNodeCaption(m_context->store(), m_alias));
    }

    void runCheck(StudioContext *context) override {
        if (context == nullptr || context->checkStore() == nullptr) {
            return;
        }
        const StudioStore *store = context->checkStore();
        CommTreeEditor editor(const_cast<StudioStore *>(store), nullptr);
        QSet<QString> ownedPages;
        ownedPages.insert(pageKey());
        const QStringList boards = editor.boardsOfNode(m_alias);
        for (int b = 0; b < boards.size(); ++b) {
            ownedPages.insert(QStringLiteral("comm.board:") + boards.at(b));
            const QStringList ports = editor.portsOfBoard(boards.at(b));
            for (int p = 0; p < ports.size(); ++p) {
                ownedPages.insert(QStringLiteral("comm.port:") + ports.at(p));
                const QStringList units = editor.unitsOfPort(ports.at(p));
                for (int u = 0; u < units.size(); ++u) {
                    ownedPages.insert(QStringLiteral("db.unit:") + units.at(u));
                }
            }
        }
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGDIAODU")); ++r) {
            if (arp::studio::sameKey(
                    store->cell(QStringLiteral("CFGDIAODU"), r, QStringLiteral("NODEALIAID")),
                    m_alias)) {
                ownedPages.insert(QStringLiteral("comm.dd:") +
                                  store->primaryKeyOf(QStringLiteral("CFGDIAODU"), r));
            }
        }
        for (int r = 0; r < store->rowCount(QStringLiteral("CFGHOST")); ++r) {
            if (arp::studio::sameKey(
                    store->cell(QStringLiteral("CFGHOST"), r, QStringLiteral("NODEALIAID")),
                    m_alias)) {
                ownedPages.insert(QStringLiteral("comm.host:") +
                                  store->primaryKeyOf(QStringLiteral("CFGHOST"), r));
            }
        }
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            if (arp::studio::sameKey(
                    store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("NODEALIAID")),
                    m_alias)) {
                ownedPages.insert(QStringLiteral("db.unit:") +
                                  store->primaryKeyOf(QStringLiteral("RTUNITINFO"), r));
            }
        }

        const QVector<arp::studio::ValidationIssue> all = validateCommConfig(store);
        QVector<arp::studio::ValidationIssue> filtered;
        for (int i = 0; i < all.size(); ++i) {
            const arp::studio::ValidationIssue &it = all.at(i);
            if (ownedPages.contains(it.pageKey)) {
                filtered.append(it);
            }
        }
        arp::studio::reportValidationIssues(
            context, moduleName(), filtered, trComm("%1：检查通过").arg(pageTitle()));
    }

private:
    struct List {
        QTableView *view = nullptr;
        QStandardItemModel *model = nullptr;
    };

    List addList(const QString &name, const QString &title, const QStringList &headers,
                 QPushButton **button = nullptr, const QString &buttonText = QString()) {
        QWidget *tab = new QWidget(m_tabs);
        tab->setObjectName(name + QStringLiteral(".tab"));
        QVBoxLayout *layout = new QVBoxLayout(tab);
        const int gap = arp::ui::Metrics::gap();
        layout->setContentsMargins(gap, gap, gap, gap);
        layout->setSpacing(gap);
        if (button != nullptr) {
            QHBoxLayout *top = new QHBoxLayout;
            *button = new QPushButton(buttonText, tab);
            (*button)->setObjectName(name + QStringLiteral(".edit"));
            top->addWidget(*button);
            top->addStretch(1);
            layout->addLayout(top);
        }
        List list;
        list.model = new QStandardItemModel(tab);
        list.model->setHorizontalHeaderLabels(headers);
        list.view = new arp::ui::DataTable(tab);
        list.view->setObjectName(name);
        list.view->setModel(list.model);
        list.view->verticalHeader()->setVisible(true);
        list.view->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
        layout->addWidget(list.view, 1);
        QStandardItemModel *model = list.model;
        connect(
            list.view, &QTableView::doubleClicked, this, [this, model](const QModelIndex &index) {
                const QStandardItem *item = index.isValid() ? model->item(index.row(), 0) : nullptr;
                if (item != nullptr && !item->data(Qt::UserRole).toString().isEmpty()) {
                    m_context->requestOpen(item->data(Qt::UserRole).toString(),
                                           item->data(Qt::UserRole + 1).toString());
                }
            });
        m_tabs->addTab(tab, title);
        return list;
    }

    /* 双击一行打开的页里要定位的对象（例如网络配置总览里的那台设备）。 */
    static QString objectAt(const List &list, const QModelIndex &index) {
        const QStandardItem *item = index.isValid() ? list.model->item(index.row(), 0) : nullptr;
        return item != nullptr ? item->data(Qt::UserRole + 1).toString() : QString();
    }

    static void addRow(const List &list, const QStringList &cells, const QString &pageKey,
                       const QString &objectKey = QString()) {
        QList<QStandardItem *> items;
        for (int i = 0; i < cells.size(); ++i) {
            QStandardItem *item = new QStandardItem(cells.at(i));
            item->setEditable(false);
            items.append(item);
        }
        items.first()->setData(pageKey, Qt::UserRole);
        items.first()->setData(objectKey, Qt::UserRole + 1);
        list.model->appendRow(items);
    }

    static void clear(const List &list) { list.model->removeRows(0, list.model->rowCount()); }

    QString enabledText(const QString &raw) const {
        return arp::studio::sameKey(raw, QStringLiteral("1")) ? trComm("是") : trComm("否");
    }

    void reload() {
        const StudioStore *store = m_context->store();
        CommTreeEditor editor(m_context->store(), nullptr);
        const List lists[] = {m_machines,   m_boards,     m_acquisition,
                              m_monitoring, m_dispatches, m_hostForwards};
        for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) {
            clear(lists[i]);
        }
        const QString nodes = QStringLiteral("RTNODEINFO");
        const QVector<arp::studio::ParamSpec> nodeSpecs = arp::studio::nodeParamSpecs();
        const QStringList machines = editor.machinesOfNode(m_alias);
        for (int i = 0; i < machines.size(); ++i) {
            const QString id = machines.at(i);
            QString type = cellOf(store, nodes, id, "NODETYPE");
            for (int s = 0; s < nodeSpecs.size(); ++s) {
                if (nodeSpecs.at(s).column == QLatin1String("NODETYPE")) {
                    type = arp::studio::displayText(nodeSpecs.at(s), store, type);
                }
            }
            const bool master = arp::studio::sameKey(cellOf(store, nodes, id, "HOSTSLAVEPROP"),
                                                     QStringLiteral("1"));
            addRow(m_machines,
                   QStringList() << cellOf(store, nodes, id, "NODENAME") << id << type
                                 << (master ? trComm("主机") : trComm("备机"))
                                 << cellOf(store, nodes, id, "NODEIP1")
                                 << cellOf(store, nodes, id, "NODEIP2")
                                 << cellOf(store, nodes, id, "NODEIP3"),
                   QStringLiteral("db.network"), QStringLiteral("RTNODEINFO:") + id);
        }
        const QString boards = QStringLiteral("CFGSECTION");
        const QStringList boardIds = editor.boardsOfNode(m_alias);
        for (int i = 0; i < boardIds.size(); ++i) {
            const QString id = boardIds.at(i);
            const QString model = cellOf(store, QStringLiteral("SECTMODEL"),
                                         cellOf(store, boards, id, "SECTMODELID"), "SECTTYPENAME");
            addRow(m_boards,
                   QStringList() << cellOf(store, boards, id, "SECTNAME") << model
                                 << cellOf(store, boards, id, "SEQINNODE")
                                 << QString::number(editor.portsOfBoard(id).size()),
                   QStringLiteral("comm.board:") + id);
        }
        const QString ports = QStringLiteral("CFGCOMMPORT");
        const QStringList portIds = editor.portsOfNode(m_alias);
        QHash<QString, QString> portOfDispatch;
        QHash<QString, QString> portOfHost;
        for (int i = 0; i < portIds.size(); ++i) {
            const QString id = portIds.at(i);
            const PortKind kind = editor.portKind(id);
            const bool monitoring = editor.portUse(id) == PortUse::Monitoring;
            const QStringList dispatches = editor.dispatchesOfPort(id);
            const QStringList hosts = editor.hostsOfPort(id);
            for (int d = 0; d < dispatches.size(); ++d) {
                portOfDispatch.insert(dispatches.at(d), portTitle(store, kind, id));
            }
            for (int h = 0; h < hosts.size(); ++h) {
                portOfHost.insert(hosts.at(h), portTitle(store, kind, id));
            }
            const QString count = QString::number(monitoring ? dispatches.size() + hosts.size()
                                                             : editor.unitsOfPort(id).size());
            addRow(monitoring ? m_monitoring : m_acquisition,
                   QStringList() << portTitle(store, kind, id) << portKindName(kind)
                                 << cellOf(store, boards, cellOf(store, ports, id, "SECTID"),
                                           "SECTNAME")
                                 << protocolName(store, cellOf(store, ports, id, "PORTPROTOCOLID"))
                                 << (arp::studio::sameKey(cellOf(store, ports, id, "IFOPENED"),
                                                          QStringLiteral("1"))
                                         ? trComm("打开")
                                         : trComm("关闭"))
                                 << count,
                   QStringLiteral("comm.port:") + id);
        }
        const QString dispatchTable = QStringLiteral("CFGDIAODU");
        for (int r = 0; r < store->rowCount(dispatchTable); ++r) {
            if (!arp::studio::sameKey(store->cell(dispatchTable, r, QStringLiteral("NODEALIAID")),
                                      m_alias)) {
                continue;
            }
            const QString id = store->primaryKeyOf(dispatchTable, r);
            addRow(m_dispatches,
                   QStringList()
                       << caption(store->cell(dispatchTable, r, QStringLiteral("RES")), id)
                       << store->cell(dispatchTable, r, QStringLiteral("DDNO"))
                       << protocolName(store,
                                       store->cell(dispatchTable, r, QStringLiteral("PROTOCOLID")))
                       << enabledText(store->cell(dispatchTable, r, QStringLiteral("ISUSED")))
                       << portOfDispatch.value(id, trComm("未挂端口")),
                   QStringLiteral("comm.dd:") + id);
        }
        const QString hostTable = QStringLiteral("CFGHOST");
        for (int r = 0; r < store->rowCount(hostTable); ++r) {
            if (!arp::studio::sameKey(store->cell(hostTable, r, QStringLiteral("NODEALIAID")),
                                      m_alias)) {
                continue;
            }
            const QString id = store->primaryKeyOf(hostTable, r);
            addRow(
                m_hostForwards,
                QStringList()
                    << caption(store->cell(hostTable, r, QStringLiteral("HOSTPORTDESCRIPTION")), id)
                    << store->cell(hostTable, r, QStringLiteral("HOSTNO"))
                    << protocolName(store, store->cell(hostTable, r, QStringLiteral("PROTOCOLID")))
                    << enabledText(store->cell(hostTable, r, QStringLiteral("ISUSED")))
                    << portOfHost.value(id, trComm("未挂端口")),
                QStringLiteral("comm.host:") + id);
        }
        for (size_t i = 0; i < sizeof(lists) / sizeof(lists[0]); ++i) {
            arp::ui::DataTable::fitColumns(lists[i].view, 4, 32);
        }
        emit titleChanged();
    }

    QString m_alias;
    StudioContext *m_context;
    QTabWidget *m_tabs;
    QPushButton *m_editMachine;
    List m_machines;
    List m_boards;
    List m_acquisition;
    List m_monitoring;
    List m_dispatches;
    List m_hostForwards;
};

arp::studio::ConfigPage *createNodePage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString alias = keyOf(key);
    // 只认通讯类节点的逻辑号；普通服务器、客户端等在网络配置里（不做兼容兜底）。
    if (!CommTreeEditor(context->store(), nullptr).nodeAliases().contains(alias)) {
        return nullptr;
    }
    return new CommNodePage(alias, context, parent);
}

arp::studio::ParamSpec spec(const char *column, const QString &label, arp::studio::ParamKind kind,
                            const QString &unit = QString()) {
    arp::studio::ParamSpec item;
    item.column = QLatin1String(column);
    item.label = label;
    item.kind = kind;
    item.unit = unit;
    return item;
}

arp::studio::ParamSpec choice(const char *column, const QString &label, const QStringList &values,
                              const QStringList &texts) {
    arp::studio::ParamSpec item = spec(column, label, arp::studio::ParamKind::Choice);
    for (int i = 0; i < values.size(); ++i) {
        item.choices.append(arp::studio::ParamChoice{values.at(i), texts.at(i)});
    }
    return item;
}

// 端口页的参数：按端口种类只列用得上的项。规约与备用口下拉来自规约目录与同板端口。
QVector<arp::studio::ParamSpec> portParams(PortKind kind, const StudioStore *store,
                                           const QString &portId) {
    using arp::studio::ParamKind;
    QVector<arp::studio::ParamSpec> params;
    params.append(spec("PORTNAME", trComm("端口名称"), ParamKind::Text));
    params.append(choice("IFOPENED", trComm("是否打开"), QStringList() << QStringLiteral("0") << QStringLiteral("1"),
                         QStringList() << trComm("关闭") << trComm("打开")));
    QStringList ids;
    QStringList names;
    for (int i = 0; i < store->rowCount(QStringLiteral("PROTOCOLS")); ++i) {
        ids << store->cell(QStringLiteral("PROTOCOLS"), i, QStringLiteral("PROTOCOLID"));
        names << store->cell(QStringLiteral("PROTOCOLS"), i, QStringLiteral("PROTOCOLNAME"));
    }
    params.append(choice("PORTPROTOCOLID", trComm("规约"), ids, names));
    params.append(spec("POLLINGINTV", trComm("轮询间隔"), ParamKind::Integer, trComm("毫秒")));
    params.append(spec("IDLEINTV", trComm("空闲间隔"), ParamKind::Integer, trComm("毫秒")));
    {
        QStringList slaveValues;
        QStringList slaveTexts;
        slaveValues << QStringLiteral("0");
        slaveTexts << trComm("无备用口");
        const QString portsTable = QStringLiteral("CFGCOMMPORT");
        const QString nodeAlias = cellOf(store, portsTable, portId, "NODEALIAID").trimmed();
        const QString sectId = cellOf(store, portsTable, portId, "SECTID").trimmed();
        CommTreeEditor treeEditor(const_cast<StudioStore *>(store), nullptr);
        for (int r = 0; r < store->rowCount(portsTable); ++r) {
            const QString candId = store->primaryKeyOf(portsTable, r);
            if (arp::studio::sameKey(candId, portId)) {
                continue;
            }
            if (!arp::studio::sameKey(store->cell(portsTable, r, QStringLiteral("NODEALIAID")),
                                      nodeAlias) ||
                !arp::studio::sameKey(store->cell(portsTable, r, QStringLiteral("SECTID")),
                                      sectId)) {
                continue;
            }
            const QString inSect =
                store->cell(portsTable, r, QStringLiteral("PORTINSECTID")).trimmed();
            if (inSect.isEmpty() || slaveValues.contains(inSect)) {
                continue;
            }
            slaveValues << inSect;
            slaveTexts << portTitle(store, treeEditor.portKind(candId), candId);
        }
        params.append(choice("SLAVEPORTINSECTID", trComm("备用口"), slaveValues, slaveTexts));
    }
    if (kind == PortKind::Serial) {
        params.append(choice("PARAASYNBAUD", trComm("波特率"),
                             QStringList() << QStringLiteral("1200") << QStringLiteral("2400") << QStringLiteral("4800")
                                           << QStringLiteral("9600") << QStringLiteral("19200") << QStringLiteral("38400")
                                           << QStringLiteral("57600") << QStringLiteral("115200"),
                             QStringList() << QStringLiteral("1200") << QStringLiteral("2400") << QStringLiteral("4800")
                                           << QStringLiteral("9600") << QStringLiteral("19200") << QStringLiteral("38400")
                                           << QStringLiteral("57600") << QStringLiteral("115200")));
        params.append(choice(
            "PARAASYNDATABIT", trComm("数据位"),
            QStringList() << QStringLiteral("6") << QStringLiteral("7") << QStringLiteral("8"),
            QStringList() << QStringLiteral("6") << QStringLiteral("7") << QStringLiteral("8")));
        params.append(choice(
            "PARAASYNSTOPBIT", trComm("停止位"),
            QStringList() << QStringLiteral("0") << QStringLiteral("1") << QStringLiteral("2"),
            QStringList() << QStringLiteral("1") << QStringLiteral("1.5") << QStringLiteral("2")));
        params.append(choice("PARAASYNCHECKBIT", trComm("校验"),
                             QStringList() << QString::number(kParityNone) << QString::number(kParityOdd)
                                           << QString::number(kParityEven),
                             QStringList() << trComm("无") << trComm("奇") << trComm("偶")));
        params.append(choice("PARAASYNMODE", trComm("COM 模式"),
                             QStringList() << QStringLiteral("0") << QStringLiteral("1"),
                             QStringList() << trComm("异步") << trComm("同步")));
    } else if (kind == PortKind::Network) {
        params.append(spec("BOUNDNET", trComm("绑定物理网口"), ParamKind::Integer));
        // 端口级地址是这个口连接的对端，不是本机网卡（本机网卡见「绑定物理网口」）。采集口按它连一个
        // 对端；IEC 61850 的口每台装置各连各的，用装置的 A网IP、B网IP（下面「端口上的装置」）。
        arp::studio::ParamSpec netA = spec("PARANETADDR", trComm("A 网地址"), ParamKind::Text);
        netA.note = trComm("对端的 A 网 IP（采集口填装置或子站的，监控口填主站的），不是本机网卡地址；"
                           "IEC 61850 口留空时用各装置的 A网IP");
        params.append(netA);
        arp::studio::ParamSpec netB = spec("PARANETADDRB", trComm("B 网地址"), ParamKind::Text);
        netB.note = trComm("对端的 B 网 IP；单网留空。装置设成双网时，这里和装置的 B网IP 至少填一个");
        params.append(netB);
        params.append(spec("PARANETPORT", trComm("端口号"), ParamKind::Integer));
        params.append(spec("PARANETMASK", trComm("子网掩码"), ParamKind::Text));
        params.append(spec("PARANETGATE", trComm("网关"), ParamKind::Text));
        params.append(spec("PARANETSPEED", trComm("速率"), ParamKind::Integer));
        params.append(spec("PARANETRUNMODE", trComm("运行方式"), ParamKind::Integer));
        params.append(choice("IFUSEFLOATIP", trComm("使用浮动地址"), QStringList() << QStringLiteral("0") << QStringLiteral("1"),
                             QStringList() << trComm("否") << trComm("是")));
    } else if (kind == PortKind::Can) {
        params.append(choice("PARACANMODE", trComm("帧标识"), QStringList() << QStringLiteral("0") << QStringLiteral("1"),
                             QStringList() << trComm("11 位标准帧") << trComm("29 位扩展帧")));
        arp::studio::ParamSpec canSpeed = choice(
            "PARACANSPEED", trComm("速率"),
            QStringList() << QStringLiteral("10") << QStringLiteral("20") << QStringLiteral("50")
                          << QStringLiteral("100") << QStringLiteral("125") << QStringLiteral("250")
                          << QStringLiteral("500") << QStringLiteral("800")
                          << QStringLiteral("1000"),
            QStringList() << QStringLiteral("10") << QStringLiteral("20") << QStringLiteral("50")
                          << QStringLiteral("100") << QStringLiteral("125") << QStringLiteral("250")
                          << QStringLiteral("500") << QStringLiteral("800")
                          << QStringLiteral("1000"));
        canSpeed.unit = trComm("千比特每秒 (Kbps)");
        params.append(canSpeed);
    }
    return params;
}

enum class ProtocolFamily {
    Iec104,
    Modbus,
    Iec61850,
    Iec103,
    Iec101,
    Can,
    Other,
};

ProtocolFamily classifyProtocol(const StudioStore *store, const QString &rawProtocolId,
                                QString *outDisplayName = nullptr) {
    const QString protoId = rawProtocolId.trimmed();
    QString protoName;
    QString realId;
    if (store != nullptr && !protoId.isEmpty()) {
        const QString protoTable = QStringLiteral("PROTOCOLS");
        const int r = store->findRow(protoTable, QStringLiteral("PROTOCOLID"), protoId);
        if (r >= 0) {
            protoName = store->cell(protoTable, r, QStringLiteral("PROTOCOLNAME")).trimmed();
            realId = store->cell(protoTable, r, QStringLiteral("REALPROTOCOLID")).trimmed();
        }
    }
    if (outDisplayName != nullptr) {
        if (!protoName.isEmpty()) {
            *outDisplayName = protoName;
        } else if (!protoId.isEmpty()) {
            *outDisplayName = trComm("规约 %1").arg(protoId);
        } else {
            *outDisplayName = trComm("未选择规约");
        }
    }
    bool okId = false;
    const qlonglong idNum = protoId.toLongLong(&okId);
    bool okReal = false;
    const qlonglong realNum = realId.toLongLong(&okReal);
    const QString upperName = protoName.toUpper();
    const auto hasId = [&](qlonglong target) {
        return (okId && idNum == target) || (okReal && realNum == target);
    };

    if (hasId(61850) || upperName.contains(QLatin1String("61850"))) {
        return ProtocolFamily::Iec61850;
    }
    if (hasId(104) || upperName.contains(QLatin1String("104"))) {
        return ProtocolFamily::Iec104;
    }
    if (hasId(3) || hasId(4) || hasId(502) || upperName.contains(QLatin1String("MODBUS"))) {
        return ProtocolFamily::Modbus;
    }
    if (hasId(103) || upperName.contains(QLatin1String("103"))) {
        return ProtocolFamily::Iec103;
    }
    if (hasId(101) || upperName.contains(QLatin1String("101")) ||
        upperName.contains(QLatin1String("CDT"))) {
        return ProtocolFamily::Iec101;
    }
    if (hasId(5) || upperName.contains(QLatin1String("CAN"))) {
        return ProtocolFamily::Can;
    }
    return ProtocolFamily::Other;
}

QString livePortField(const StudioStore *store, const QString &portId,
                      const arp::studio::RecordBuffer *portBuffer, const char *column) {
    if (portBuffer != nullptr && portBuffer->count() > 0 && portBuffer->definition() != nullptr) {
        const int col = portBuffer->definition()->indexOf(QLatin1String(column));
        if (col >= 0) {
            return portBuffer->value(0, col).trimmed();
        }
    }
    return cellOf(store, QStringLiteral("CFGCOMMPORT"), portId, column).trimmed();
}

enum class ProtoChoiceKind {
    None,
    Isolation,
    TimeBase,
    SetpointType,
    SetpointSbo,
    SbFlag,
    RequireSwitchSbo,
    ModbusByteOrder,
    ModbusAiType,
    ModbusDiFc,
    ModbusAiFc,
    ModbusBlockRead,
    AwaitCmdTerm,
};

struct ProtoParamItem {
    const char *key;
    const char *label;
    const char *hint;
    int group;
    ProtoChoiceKind choiceKind;
};

struct ProtoParamGroupSpec {
    QString title;
    QVector<ProtoParamItem> items;
};

QVector<arp::studio::ParamChoice> protoChoicesFor(ProtoChoiceKind kind) {
    using arp::studio::ParamChoice;
    QVector<ParamChoice> list;
    switch (kind) {
        case ProtoChoiceKind::Isolation:
            list.append(ParamChoice{QString(), trComm("默认（无隔离）")});
            list.append(ParamChoice{QStringLiteral("NONE"), trComm("无隔离")});
            list.append(ParamChoice{QStringLiteral("FORWARD"), trComm("正向单向隔离")});
            break;
        case ProtoChoiceKind::TimeBase:
            list.append(ParamChoice{QString(), trComm("默认（协调世界时 UTC）")});
            list.append(ParamChoice{QStringLiteral("LOCAL"), trComm("本地时间（北京时间）")});
            list.append(ParamChoice{QStringLiteral("UTC"), trComm("协调世界时（UTC）")});
            break;
        case ProtoChoiceKind::SetpointType:
            list.append(ParamChoice{QString(), trComm("默认（按遥设点类型）")});
            list.append(ParamChoice{QStringLiteral("NORM"), trComm("归一化值")});
            list.append(ParamChoice{QStringLiteral("SCALED"), trComm("标度化值")});
            list.append(ParamChoice{QStringLiteral("FLOAT"), trComm("短浮点数")});
            break;
        case ProtoChoiceKind::SetpointSbo:
            list.append(ParamChoice{QString(), trComm("默认（直接执行）")});
            list.append(ParamChoice{QStringLiteral("0"), trComm("直接执行")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("先选择后执行")});
            break;
        case ProtoChoiceKind::SbFlag:
            list.append(ParamChoice{QString(), trComm("默认（带置数品质位）")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("带置数品质位上送")});
            list.append(ParamChoice{QStringLiteral("0"), trComm("去掉置数品质位上送")});
            break;
        case ProtoChoiceKind::RequireSwitchSbo:
            list.append(ParamChoice{QString(), trComm("默认（允许直控）")});
            list.append(ParamChoice{QStringLiteral("0"), trComm("允许直接执行")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("强制先选择后执行")});
            break;
        case ProtoChoiceKind::ModbusByteOrder:
            list.append(ParamChoice{QString(), trComm("默认（ABCD 高字在前）")});
            list.append(ParamChoice{QStringLiteral("ABCD"), trComm("高字高字节在前 (ABCD)")});
            list.append(ParamChoice{QStringLiteral("CDAB"), trComm("低字在前 / 字交换 (CDAB)")});
            list.append(ParamChoice{QStringLiteral("BADC"), trComm("字内字节交换 (BADC)")});
            list.append(ParamChoice{QStringLiteral("DCBA"), trComm("完全反序 (DCBA)")});
            break;
        case ProtoChoiceKind::ModbusAiType:
            list.append(ParamChoice{QString(), trComm("默认（16 位有符号整数 I16）")});
            list.append(ParamChoice{QStringLiteral("I16"), trComm("16 位有符号整数 (I16)")});
            list.append(ParamChoice{QStringLiteral("U16"), trComm("16 位无符号整数 (U16)")});
            list.append(ParamChoice{QStringLiteral("I32"), trComm("32 位有符号整数 (I32)")});
            list.append(ParamChoice{QStringLiteral("U32"), trComm("32 位无符号整数 (U32)")});
            list.append(ParamChoice{QStringLiteral("F32"), trComm("32 位单精度浮点 (F32)")});
            list.append(ParamChoice{QStringLiteral("F64"), trComm("64 位双精度浮点 (F64)")});
            list.append(ParamChoice{QStringLiteral("U64"), trComm("64 位无符号整数 (U64)")});
            list.append(ParamChoice{QStringLiteral("BCD"), trComm("BCD 码 (BCD)")});
            break;
        case ProtoChoiceKind::ModbusDiFc:
            list.append(ParamChoice{QString(), trComm("默认（02 读离散输入）")});
            list.append(ParamChoice{QStringLiteral("2"), trComm("02 读离散输入")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("01 读线圈状态")});
            break;
        case ProtoChoiceKind::ModbusAiFc:
            list.append(ParamChoice{QString(), trComm("默认（03 读保持寄存器）")});
            list.append(ParamChoice{QStringLiteral("3"), trComm("03 读保持寄存器")});
            list.append(ParamChoice{QStringLiteral("4"), trComm("04 读输入寄存器")});
            break;
        case ProtoChoiceKind::ModbusBlockRead:
            list.append(ParamChoice{QString(), trComm("默认（开启合并块读）")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("开启合并块读")});
            list.append(ParamChoice{QStringLiteral("0"), trComm("逐点单读")});
            break;
        case ProtoChoiceKind::AwaitCmdTerm:
            list.append(ParamChoice{QString(), trComm("默认")});
            list.append(ParamChoice{QStringLiteral("1"), trComm("是（等待命令终止报文）")});
            list.append(ParamChoice{QStringLiteral("0"), trComm("否（收到肯定响应即完成）")});
            break;
        case ProtoChoiceKind::None:
            break;
    }
    return list;
}

QString normalizeProtoChoiceValue(ProtoChoiceKind kind, const QString &raw) {
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty()) {
        return QString();
    }
    const QString upper = trimmed.toUpper();
    if (kind == ProtoChoiceKind::SetpointType) {
        if (upper == QLatin1String("4") || upper == QLatin1String("NORMALIZED")) {
            return QStringLiteral("NORM");
        }
        if (upper == QLatin1String("5")) {
            return QStringLiteral("SCALED");
        }
        if (upper == QLatin1String("6") || upper == QLatin1String("SHORTFLOAT")) {
            return QStringLiteral("FLOAT");
        }
    }
    if (kind == ProtoChoiceKind::SetpointSbo || kind == ProtoChoiceKind::RequireSwitchSbo ||
        kind == ProtoChoiceKind::ModbusBlockRead || kind == ProtoChoiceKind::AwaitCmdTerm ||
        kind == ProtoChoiceKind::SbFlag) {
        if (upper == QLatin1String("TRUE") || upper == QLatin1String("YES") ||
            upper == QLatin1String("ON")) {
            return QStringLiteral("1");
        }
        if (upper == QLatin1String("FALSE") || upper == QLatin1String("NO") ||
            upper == QLatin1String("OFF")) {
            return QStringLiteral("0");
        }
    }
    return upper;
}

QVector<ProtoParamGroupSpec> protocolGroupsFor(ProtocolFamily family, bool monitoring) {
    QVector<ProtoParamGroupSpec> groups;
    const auto addGroup = [&](const QString &title, const ProtoParamItem *items, std::size_t n) {
        ProtoParamGroupSpec g;
        g.title = title;
        for (std::size_t i = 0; i < n; ++i) {
            g.items.append(items[i]);
        }
        groups.append(g);
    };

    if (family == ProtocolFamily::Iec104 && !monitoring) {
        static const ProtoParamItem kLink[] = {
            {"ISOLATION", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "隔离方式"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "横向物理隔离装置部署方向"), 0,
             ProtoChoiceKind::Isolation},
            {"CP56TIMEBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "时标基准"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "CP56Time2a 报文时标解释基准"), 0,
             ProtoChoiceKind::TimeBase},
            {"ONEWAYTIMEOUT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单向接收中断判定"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，留空默认 180"), 0,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kPoll[] = {
            {"GIPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "总召唤周期"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，留空默认"), 1,
             ProtoChoiceKind::None},
            {"CIPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "电能召唤周期"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，留空默认"), 1,
             ProtoChoiceKind::None},
            {"CSPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "对时周期"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，留空默认"), 1,
             ProtoChoiceKind::None},
            {"QCC", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "电能召唤限定词"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "0..255，留空默认 5"), 1,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kCtrl[] = {
            {"SETPOINTTYPE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "设点报文类型"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "下发设点命令的 ASDU 数据类型"), 2,
             ProtoChoiceKind::SetpointType},
            {"SETPOINTSBO", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "设点控制过程"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "设点命令采用直控或先选择后执行"), 2,
             ProtoChoiceKind::SetpointSbo},
            {"CTRLBURST", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单轮控制并发上限"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "条，留空默认"), 2,
             ProtoChoiceKind::None},
            {"POLLGUARDMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "控制后轮询避让"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认"), 2,
             ProtoChoiceKind::None},
        };
        addGroup(trComm("IEC 104 链路隔离与时标"), kLink, sizeof(kLink) / sizeof(kLink[0]));
        addGroup(trComm("IEC 104 周期召唤与对时"), kPoll, sizeof(kPoll) / sizeof(kPoll[0]));
        addGroup(trComm("IEC 104 遥控与设点调度"), kCtrl, sizeof(kCtrl) / sizeof(kCtrl[0]));
        return groups;
    }

    if (family == ProtocolFamily::Iec104 && monitoring) {
        static const ProtoParamItem kLink[] = {
            {"ISOLATION", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "隔离方式"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "横向物理隔离装置部署方向"), 0,
             ProtoChoiceKind::Isolation},
            {"CP56TIMEBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "上送时标基准"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "对上转发 CP56Time2a 报文时标基准"), 0,
             ProtoChoiceKind::TimeBase},
            {"ONEWAYTIMEOUT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单向通道静默判定"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，留空默认 180"), 0,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kFwd[] = {
            {"COMMONADDRESS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "公共地址"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "1..65534，留空默认 1"), 1,
             ProtoChoiceKind::None},
            {"SBFLAG", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "人工置数品质透传"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "人工置数测点上送时是否携带替换品质位"), 1,
             ProtoChoiceKind::SbFlag},
            {"REQUIRESWITCHSBO", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥控强制先选后执"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "主站下发开关类遥控是否强制先选择后执行"), 1,
             ProtoChoiceKind::RequireSwitchSbo},
            {"YXADDRBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥信起始信息体地址"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "信息体地址偏移基数，留空默认 0（直接取 DDSEQID）"), 1,
             ProtoChoiceKind::None},
            {"YCADDRBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥测起始信息体地址"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "信息体地址偏移基数，留空默认 0（如 1 起编号可填 16384）"), 1,
             ProtoChoiceKind::None},
            {"YMADDRBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥脉起始信息体地址"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "信息体地址偏移基数，留空默认 0（如 1 起编号可填 25600）"), 1,
             ProtoChoiceKind::None},
            {"YKADDRBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥控起始信息体地址"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "信息体地址偏移基数，留空默认 0（如 1 起编号可填 24576）"), 1,
             ProtoChoiceKind::None},
        };
        addGroup(trComm("IEC 104 对上链路与时标"), kLink, sizeof(kLink) / sizeof(kLink[0]));
        addGroup(trComm("IEC 104 转发基址与远方控制约束"), kFwd, sizeof(kFwd) / sizeof(kFwd[0]));
        return groups;
    }

    if (family == ProtocolFamily::Modbus) {
        static const ProtoParamItem kTiming[] = {
            {"RESPONSETIMEOUT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "应答超时"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空按波特率或网口默认计算"), 0,
             ProtoChoiceKind::None},
            {"RETRYCOUNT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "超时重发次数"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "次，0 不重发，留空默认 3"), 0,
             ProtoChoiceKind::None},
            {"FRAMEINTV", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "帧间最小间隔"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，慢速串口从站可设 10..50，留空默认"), 0,
             ProtoChoiceKind::None},
            {"CSPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "对时周期"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 禁用对时，留空按装置规则默认"), 0,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kDecode[] = {
            {"MODBUSBYTEORDER", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "默认字节序"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "多寄存器多字节数值的拼接字节序"), 1,
             ProtoChoiceKind::ModbusByteOrder},
            {"MODBUSAITYPE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "默认遥测数据类型"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "未单配规则时遥测寄存器的数据类型"), 1,
             ProtoChoiceKind::ModbusAiType},
            {"MODBUSDIFC", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "默认遥信功能码"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "未单配规则时轮询遥信使用的功能码"), 1,
             ProtoChoiceKind::ModbusDiFc},
            {"MODBUSAIFC", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "默认遥测功能码"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "未单配规则时轮询遥测使用的功能码"), 1,
             ProtoChoiceKind::ModbusAiFc},
            {"MODBUSBLOCKREAD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "连续地址合并块读"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "相邻寄存器合并单帧读取以提升轮询效率"), 1,
             ProtoChoiceKind::ModbusBlockRead},
        };
        static const ProtoParamItem kCtrl[] = {
            {"CTRLBURST", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单轮控制并发上限"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "条，留空默认"), 2,
             ProtoChoiceKind::None},
            {"POLLGUARDMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "控制后轮询避让"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认"), 2,
             ProtoChoiceKind::None},
        };
        addGroup(trComm("Modbus 轮询时序与重发"), kTiming, sizeof(kTiming) / sizeof(kTiming[0]));
        addGroup(trComm("Modbus 默认功能码与数据解析"), kDecode,
                 sizeof(kDecode) / sizeof(kDecode[0]));
        addGroup(trComm("Modbus 遥控与设点调度"), kCtrl, sizeof(kCtrl) / sizeof(kCtrl[0]));
        return groups;
    }

    if (family == ProtocolFamily::Iec61850) {
        static const ProtoParamItem kMms[] = {
            {"ARCBNO", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "A 网报告控制块实例号"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "1..99（如 01），留空自动匹配"), 0,
             ProtoChoiceKind::None},
            {"BRCBNO", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "B 网报告控制块实例号"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "1..99（如 02），双网分订不同实例时填写"), 0,
             ProtoChoiceKind::None},
            {"KEEPALIVEMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "MMS 保活探测周期"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认 15000"), 0,
             ProtoChoiceKind::None},
            {"REQUESTTIMEOUTMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "MMS 请求应答超时"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认 5000"), 0,
             ProtoChoiceKind::None},
            {"RCBSILENTMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "报告静默重订阅超时"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，0 不启用，留空默认"), 0,
             ProtoChoiceKind::None},
            {"AWAITCMDTERM", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "遥控等待命令终止报文"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "增强控制模型下是否等待 CommandTermination"), 0,
             ProtoChoiceKind::AwaitCmdTerm},
            {"ENTRYIDDIR", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "缓存报告续传目录"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "断线重连 EntryID 持久化目录，留空不落盘"), 0,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kOsi[] = {
            {"OSITSEL", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "远端传输选择器 (TSEL)"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "十六进制字节串，如 0001，留空按标准默认"), 1,
             ProtoChoiceKind::None},
            {"OSISSEL", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "远端会话选择器 (SSEL)"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "十六进制字节串，如 0001，留空按标准默认"), 1,
             ProtoChoiceKind::None},
            {"OSIPSEL", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "远端表示选择器 (PSEL)"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "十六进制字节串，如 00000001，留空按标准默认"), 1,
             ProtoChoiceKind::None},
            {"OSIAPTITLE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "被叫应用进程标题"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "点分或逗号分隔 OID，如 1.1.1.999.1"), 1,
             ProtoChoiceKind::None},
            {"OSIAEQUAL", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "被叫应用实体限定词"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "非负整数，如 12，留空默认"), 1,
             ProtoChoiceKind::None},
        };
        addGroup(trComm("IEC 61850 MMS 关联与报告订阅"), kMms, sizeof(kMms) / sizeof(kMms[0]));
        addGroup(trComm("IEC 61850 OSI 寻址参数（高级）"), kOsi, sizeof(kOsi) / sizeof(kOsi[0]));
        return groups;
    }

    if (family == ProtocolFamily::Iec103 || family == ProtocolFamily::Iec101 ||
        family == ProtocolFamily::Can) {
        static const ProtoParamItem kPoll[] = {
            {"RESPONSETIMEOUT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "应答超时"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空按规约与速率默认计算"), 0,
             ProtoChoiceKind::None},
            {"RETRYCOUNT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "超时重发次数"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "次，0 不重发，留空默认 3"), 0,
             ProtoChoiceKind::None},
        };
        static const ProtoParamItem kCtrl[] = {
            {"CTRLBURST", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单轮控制并发上限"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "条，留空默认"), 1,
             ProtoChoiceKind::None},
            {"POLLGUARDMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "控制后轮询避让"),
             QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认"), 1,
             ProtoChoiceKind::None},
        };
        const QString prefix = family == ProtocolFamily::Iec103 ? trComm("IEC 103 ")
                             : family == ProtocolFamily::Can    ? trComm("CAN 总线 ")
                                                                : trComm("串口规约 ");
        addGroup(prefix + trComm("轮询应答与重发"), kPoll, sizeof(kPoll) / sizeof(kPoll[0]));
        addGroup(prefix + trComm("遥控与轮询调度"), kCtrl, sizeof(kCtrl) / sizeof(kCtrl[0]));
        return groups;
    }

    static const ProtoParamItem kGeneric[] = {
        {"CTRLBURST", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单轮控制并发上限"),
         QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "条，留空默认"), 0, ProtoChoiceKind::None},
        {"POLLGUARDMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "控制后轮询避让"),
         QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认"), 0, ProtoChoiceKind::None},
        {"MANUALHOLDMS", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "人工控制保持时长"),
         QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "毫秒，留空默认"), 0, ProtoChoiceKind::None},
        {"CTRLQUEUE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "控制队列容量"),
         QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "条，留空默认"), 0, ProtoChoiceKind::None},
    };
    addGroup(trComm("通用控制与轮询调度"), kGeneric, sizeof(kGeneric) / sizeof(kGeneric[0]));
    return groups;
}

// 规约参数页签：严格按端口当前所选规约（及采集/监控用途）动态展示对应的规约参数表单；
// 当在「端口参数」中切换规约时，本页实时切换为对应规约的专属参数界面。
QWidget *protocolParamTab(StudioContext *context, const QString &portId,
                          arp::studio::RecordBuffer *portBuffer) {
    QScrollArea *scroll = new QScrollArea;
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);

    QWidget *canvas = new QWidget(scroll);
    QVBoxLayout *outer = new QVBoxLayout(canvas);
    const int gap = arp::ui::Metrics::gap();
    outer->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
    outer->setSpacing(gap * 2);

    QWidget *column = new QWidget(canvas);
    const int chars = column->fontMetrics().averageCharWidth();
    column->setMaximumWidth(chars * 92);
    QVBoxLayout *colLayout = new QVBoxLayout(column);
    colLayout->setContentsMargins(0, 0, 0, 0);
    colLayout->setSpacing(gap * 2);

    std::shared_ptr<CommTreeEditor> editor(
        new CommTreeEditor(context->store(), commUndoStack(context)));
    std::shared_ptr<QString> activeSig(new QString);

    const auto rebuildForCurrentProtocol = [context, portId, portBuffer, column, colLayout, editor,
                                            activeSig, gap, chars]() {
        const StudioStore *store = context->store();
        const QString rawProto = livePortField(store, portId, portBuffer, "PORTPROTOCOLID");
        const QString rawUsage = livePortField(store, portId, portBuffer, "PORTUSAGE");
        const bool monitoring = (rawUsage == QLatin1String("0"));
        QString protoDisplayName;
        const ProtocolFamily family = classifyProtocol(store, rawProto, &protoDisplayName);
        const QString sig = QStringLiteral("%1|%2|%3")
                                .arg(static_cast<int>(family))
                                .arg(monitoring ? 1 : 0)
                                .arg(protoDisplayName);
        if (*activeSig == sig) {
            return;
        }
        *activeSig = sig;

        while (QLayoutItem *child = colLayout->takeAt(0)) {
            if (QWidget *w = child->widget()) {
                delete w;
            }
            delete child;
        }

        QLabel *banner = new QLabel(
            trComm("当前端口规约：%1（%2）")
                .arg(protoDisplayName,
                     monitoring ? trComm("对上监控转发") : trComm("对下数据采集")),
            column);
        banner->setObjectName(QStringLiteral("comm.param.banner"));
        arp::ui::TextRoles::apply(banner, arp::ui::TextRole::Title);
        colLayout->addWidget(banner);

        if (family == ProtocolFamily::Other) {
            QLabel *emptyHint = new QLabel(
                trComm("当前规约无专用协议层扩展项（仅显示通用调度参数）；在「端口参数」中切换规约后，"
                       "本页将自动切换为对应规约的配置界面。"),
                column);
            emptyHint->setWordWrap(true);
            arp::ui::TextRoles::apply(emptyHint, arp::ui::TextRole::Hint);
            colLayout->addWidget(emptyHint);
        }

        const QVector<ProtoParamGroupSpec> groups = protocolGroupsFor(family, monitoring);
        for (int g = 0; g < groups.size(); ++g) {
            QGroupBox *box = new QGroupBox(groups.at(g).title, column);
            QFormLayout *form = new QFormLayout(box);
            form->setContentsMargins(gap * 2, gap * 2, gap * 2, gap * 2);
            form->setHorizontalSpacing(gap * 2);
            form->setVerticalSpacing(gap);
            form->setFieldGrowthPolicy(QFormLayout::ExpandingFieldsGrow);

            const QVector<ProtoParamItem> &items = groups.at(g).items;
            for (int i = 0; i < items.size(); ++i) {
                const QString key = QLatin1String(items.at(i).key);
                const ProtoChoiceKind choiceKind = items.at(i).choiceKind;
                QWidget *fieldRow = new QWidget(box);
                QHBoxLayout *rowLayout = new QHBoxLayout(fieldRow);
                rowLayout->setContentsMargins(0, 0, 0, 0);
                rowLayout->setSpacing(gap * 2);

                QLabel *hint = new QLabel(trComm(items.at(i).hint), fieldRow);
                arp::ui::TextRoles::apply(hint, arp::ui::TextRole::Hint);
                hint->setWordWrap(true);

                if (choiceKind != ProtoChoiceKind::None) {
                    QComboBox *combo = new QComboBox(fieldRow);
                    combo->setObjectName(QStringLiteral("comm.param.") + key);
                    combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
                    const QVector<arp::studio::ParamChoice> opts = protoChoicesFor(choiceKind);
                    for (int c = 0; c < opts.size(); ++c) {
                        combo->addItem(opts.at(c).text, opts.at(c).value);
                    }
                    const auto syncCombo = [editor, portId, key, choiceKind, combo]() {
                        const QString raw = editor->protocolParam(portId, key);
                        const QString norm = normalizeProtoChoiceValue(choiceKind, raw);
                        int matched = -1;
                        for (int c = 0; c < combo->count(); ++c) {
                            const QString data = combo->itemData(c).toString();
                            if (data.compare(norm, Qt::CaseInsensitive) == 0 ||
                                data.compare(raw.trimmed(), Qt::CaseInsensitive) == 0) {
                                matched = c;
                                break;
                            }
                        }
                        if (matched < 0 && !raw.trimmed().isEmpty()) {
                            combo->addItem(raw.trimmed(), raw.trimmed());
                            matched = combo->count() - 1;
                        }
                        if (matched >= 0 && combo->currentIndex() != matched) {
                            const bool blocked = combo->blockSignals(true);
                            combo->setCurrentIndex(matched);
                            combo->blockSignals(blocked);
                        }
                    };
                    syncCombo();
                    combo->setEnabled(context->canEdit());

                    rowLayout->addWidget(combo);
                    rowLayout->addWidget(hint, 1);

                    QObject::connect(
                        combo,
                        static_cast<void (QComboBox::*)(int)>(&QComboBox::currentIndexChanged),
                        [context, editor, portId, key, choiceKind, combo, syncCombo](int idx) {
                            if (idx < 0) {
                                return;
                            }
                            const QString chosen = combo->itemData(idx).toString();
                            const QString curRaw = editor->protocolParam(portId, key);
                            if (chosen == curRaw.trimmed() ||
                                (!curRaw.trimmed().isEmpty() &&
                                 chosen == normalizeProtoChoiceValue(choiceKind, curRaw))) {
                                return;
                            }
                            QString error;
                            if (!editor->setProtocolParam(portId, key, chosen, &error)) {
                                context->report(arp::studio::MessageLevel::Warning, moduleName(),
                                                error);
                                syncCombo();
                            }
                        });
                    QObject::connect(context->store(), &StudioStore::changed, combo, syncCombo);
                    QObject::connect(context, &StudioContext::sessionChanged, combo,
                                     [context, combo]() { combo->setEnabled(context->canEdit()); });
                } else {
                    QLineEdit *edit = new QLineEdit(editor->protocolParam(portId, key), fieldRow);
                    edit->setObjectName(QStringLiteral("comm.param.") + key);
                    edit->setPlaceholderText(trComm(items.at(i).hint));
                    edit->setMinimumWidth(chars * 22);
                    edit->setMaximumWidth(chars * 30);
                    edit->setEnabled(context->canEdit());

                    rowLayout->addWidget(edit);
                    rowLayout->addWidget(hint, 1);

                    QObject::connect(edit, &QLineEdit::editingFinished,
                                     [context, editor, portId, key, edit]() {
                                         if (edit->text().trimmed() ==
                                             editor->protocolParam(portId, key)) {
                                             return;
                                         }
                                         QString error;
                                         if (!editor->setProtocolParam(portId, key, edit->text(),
                                                                       &error)) {
                                             context->report(arp::studio::MessageLevel::Warning,
                                                             moduleName(), error);
                                             edit->setText(editor->protocolParam(portId, key));
                                         }
                                     });
                    QObject::connect(context->store(), &StudioStore::changed, edit,
                                     [editor, portId, key, edit]() {
                                         const QString current = editor->protocolParam(portId, key);
                                         if (edit->text() != current) {
                                             edit->setText(current);
                                         }
                                     });
                    QObject::connect(context, &StudioContext::sessionChanged, edit,
                                     [context, edit]() { edit->setEnabled(context->canEdit()); });
                }
                form->addRow(trComm(items.at(i).label), fieldRow);
            }
            colLayout->addWidget(box);
        }

        if (family == ProtocolFamily::Modbus && !monitoring) {
            QLabel *modbusNote = new QLabel(
                trComm("提示：具体装置或所属模板的寄存器分段解析、位域提取及遥控/遥调规则，请在"
                       "「端口上的装置」页签选中装置后点击工具栏「规约解析配置…」进行配置。"),
                column);
            modbusNote->setWordWrap(true);
            arp::ui::TextRoles::apply(modbusNote, arp::ui::TextRole::Hint);
            colLayout->addWidget(modbusNote);
        }

        QLabel *note = new QLabel(trComm("前置机本机配置里写了同一项时，以本机为准。"), column);
        arp::ui::TextRoles::apply(note, arp::ui::TextRole::Hint);
        colLayout->addWidget(note);
    };

    rebuildForCurrentProtocol();
    if (portBuffer != nullptr) {
        QObject::connect(portBuffer, &arp::studio::RecordBuffer::cellUpdated, scroll,
                         [rebuildForCurrentProtocol](int, int) { rebuildForCurrentProtocol(); });
        QObject::connect(portBuffer, &arp::studio::RecordBuffer::reloaded, scroll,
                         [rebuildForCurrentProtocol]() { rebuildForCurrentProtocol(); });
    }
    QObject::connect(context->store(), &StudioStore::changed, scroll,
                     [rebuildForCurrentProtocol]() { rebuildForCurrentProtocol(); });

    QHBoxLayout *alignRow = new QHBoxLayout;
    alignRow->setContentsMargins(0, 0, 0, 0);
    alignRow->addWidget(column, 1);
    alignRow->addStretch(0);
    outer->addLayout(alignRow);
    outer->addStretch(1);
    scroll->setWidget(canvas);
    return scroll;
}

arp::studio::ConfigPage *createPortPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), id) < 0) {
        return nullptr;
    }
    CommTreeEditor editor(store, commUndoStack(context));
    const PortKind kind = editor.portKind(id);
    RecordPage *page =
        new RecordPage(key, portTitle(store, kind, id), moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGCOMMPORT");
    form.key = id;
    form.title = trComm("端口参数");
    form.params = portParams(kind, store, id);
    arp::studio::ParamForm *portForm = page->addForm(form);
    arp::studio::RecordBuffer *portBuffer = portForm != nullptr ? portForm->buffer() : nullptr;
    if (editor.portUse(id) == PortUse::Acquisition) {
        RecordGridSpec units;
        units.table = QStringLiteral("RTUNITINFO");
        units.title = trComm("端口上的装置");
        // 只列采集要配的列；不在这里直接加行：直接加的装置没有点表（新建装置在数据库组态里，挂接用树上的挂装置）。
        units.columns = QStringList() << QStringLiteral("UNITNAME") << QStringLiteral("BAYID")
                                      << QStringLiteral("COMMADDR") << QStringLiteral("PROTOCOL")
                                      << QStringLiteral("DOUBLENET") << QStringLiteral("IPA")
                                      << QStringLiteral("PORTA") << QStringLiteral("IPB")
                                      << QStringLiteral("PORTB") << QStringLiteral("IEDNAME");
        const QString titles[] = {trComm("装置名称"), trComm("所属间隔"), trComm("通讯地址"),
                                  trComm("规约"),     trComm("双网"),     trComm("A网IP"),
                                  trComm("A网端口"),  trComm("B网IP"),    trComm("B网端口"),
                                  trComm("IED 名")};
        for (int c = 0; c < units.columns.size(); ++c) {
            units.columnTitles.insert(units.columns.at(c), titles[c]);
        }
        units.columnNotes.insert(
            QStringLiteral("DOUBLENET"),
            trComm("是：装置有 A、B 两个网口，前置两路都连、互为备用；B 网地址填装置的 B网IP 或端口的"
                   " B 网地址"));
        units.columnNotes.insert(
            QStringLiteral("IPA"),
            trComm("这台装置的 A 网 IP（装置级）。IEC 61850 每台装置各连各的，用这里；其它规约一个口"
                   "只连端口参数里的 A 网地址（端口级），这里只作记录"));
        units.columnNotes.insert(
            QStringLiteral("IPB"),
            trComm("这台装置的 B 网 IP（装置级），双网装置要填；IEC 61850 以外的规约按端口参数里的"
                   " B 网地址连"));
        units.allowAdd = false;
        units.choices.insert(QStringLiteral("BAYID"), [store]() {
            QVector<arp::studio::ParamChoice> choices;
            for (int r = 0; r < store->rowCount(QStringLiteral("CFGBAY")); ++r) {
                choices.append(arp::studio::ParamChoice{
                    store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("BAYID")),
                    store->cell(QStringLiteral("CFGBAY"), r, QStringLiteral("BAYNAME"))});
            }
            return choices;
        });
        units.choices.insert(QStringLiteral("PROTOCOL"),
                             [store]() { return protocolChoices(store); });
        units.choices.insert(QStringLiteral("DOUBLENET"), []() {
            QVector<arp::studio::ParamChoice> choices;
            choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("单网")});
            choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("双网")});
            return choices;
        });
        // 按与前置、通讯组态树一致的挂接规则过滤（优先 PORTLOGICID，未填时按节点+板卡+板内口号），
        // 老库里 PORTLOGICID 为空的装置也会显示出来。
        units.rowFilter = [id](const StudioStore *s, int row) {
            return CommTreeEditor(const_cast<StudioStore *>(s), nullptr).portOfUnit(row) == id;
        };
        const QString portsTable = QStringLiteral("CFGCOMMPORT");
        units.defaults.insert(QStringLiteral("PORTLOGICID"), cellOf(store, portsTable, id, "PORTLOGICID"));
        units.defaults.insert(QStringLiteral("NODEALIAID"), cellOf(store, portsTable, id, "NODEALIAID"));
        units.defaults.insert(QStringLiteral("SECTID"), cellOf(store, portsTable, id, "SECTID"));
        units.defaults.insert(QStringLiteral("MAINPORTINSECTID"), cellOf(store, portsTable, id, "PORTINSECTID"));
        units.defaults.insert(QStringLiteral("SITEID"), cellOf(store, portsTable, id, "SITEID"));
        arp::studio::RecordGrid *unitGrid = page->addGrid(units);
        // 端口页的「端口上的装置」表直接提供挂入装置与卸下所选装置，不再只依赖左侧树右键或拖放。
        QAction *mountAction = page->recordToolBar()->addAction(
            arp::ui::Icons::icon(arp::ui::IconKind::Import), trComm("挂入装置…"));
        mountAction->setObjectName(QStringLiteral("comm.port.mountUnits"));
        QAction *unmountAction = page->recordToolBar()->addAction(
            arp::ui::Icons::icon(arp::ui::IconKind::Delete), trComm("从本口卸下"));
        unmountAction->setObjectName(QStringLiteral("comm.port.unmountUnits"));
        QAction *modbusRulesAction = page->recordToolBar()->addAction(
            arp::ui::Icons::icon(arp::ui::IconKind::Settings), trComm("规约解析配置…"));
        modbusRulesAction->setObjectName(QStringLiteral("comm.port.unitModbusRules"));
        const auto syncMountButtons = [page, store, id, portBuffer, unitGrid, mountAction,
                                       unmountAction, modbusRulesAction]() {
            const bool editable = page->isEditable();
            const QList<int> selLines = unitGrid->selectedLines();
            const int selCount = selLines.size();
            mountAction->setEnabled(editable);
            unmountAction->setEnabled(editable && selCount > 0);

            const QString portProto = livePortField(store, id, portBuffer, "PORTPROTOCOLID");
            bool isModbus = classifyProtocol(store, portProto) == ProtocolFamily::Modbus;
            if (!isModbus && selCount == 1 && unitGrid->buffer() != nullptr &&
                unitGrid->buffer()->definition() != nullptr) {
                const int pCol =
                    unitGrid->buffer()->definition()->indexOf(QStringLiteral("PROTOCOL"));
                if (pCol >= 0) {
                    const QString unitProto =
                        unitGrid->buffer()->value(selLines.first(), pCol).trimmed();
                    isModbus = classifyProtocol(store, unitProto) == ProtocolFamily::Modbus;
                }
            }
            modbusRulesAction->setVisible(isModbus);
            modbusRulesAction->setEnabled(isModbus && selCount == 1);
        };
        QObject::connect(unitGrid, &arp::studio::RecordGrid::selectionChanged, page, syncMountButtons);
        if (unitGrid->buffer() != nullptr) {
            QObject::connect(unitGrid->buffer(), &arp::studio::RecordBuffer::cellUpdated, page,
                             [syncMountButtons](int, int) { syncMountButtons(); });
            QObject::connect(unitGrid->buffer(), &arp::studio::RecordBuffer::reloaded, page,
                             [syncMountButtons]() { syncMountButtons(); });
        }
        if (portBuffer != nullptr) {
            QObject::connect(portBuffer, &arp::studio::RecordBuffer::cellUpdated, page,
                             [syncMountButtons](int, int) { syncMountButtons(); });
            QObject::connect(portBuffer, &arp::studio::RecordBuffer::reloaded, page,
                             [syncMountButtons]() { syncMountButtons(); });
        }
        QObject::connect(store, &StudioStore::changed, page, syncMountButtons);
        QObject::connect(context, &StudioContext::sessionChanged, page, syncMountButtons);
        syncMountButtons();
        QObject::connect(modbusRulesAction, &QAction::triggered, page,
                         [page, context, unitGrid]() {
                             const QList<int> lines = unitGrid->selectedLines();
                             if (lines.size() != 1) {
                                 return;
                             }
                             const QString uid = unitGrid->buffer()->keyOf(lines.first());
                             if (!uid.isEmpty()) {
                                 arp::studio::editUnitModbusRulesDialog(
                                     context, uid, unitGrid->buffer(), page->undoStack(),
                                     page->isEditable(), page);
                             }
                         });
        QObject::connect(mountAction, &QAction::triggered, page, [page, context, store, id]() {
            if (!page->isEditable()) {
                return;
            }
            MountUnitsDialog dialog(store, id, page);
            if (dialog.exec() == QDialog::Accepted && !dialog.picked().isEmpty()) {
                CommTreeEditor treeEditor(store, commUndoStack(context));
                QString error;
                if (treeEditor.mountUnits(dialog.picked(), id, &error) < 0) {
                    context->report(arp::studio::MessageLevel::Warning, moduleName(), error,
                                    page->pageKey());
                }
            }
        });
        QObject::connect(unmountAction, &QAction::triggered, page,
                         [page, context, store, unitGrid]() {
                             if (!page->isEditable()) {
                                 return;
                             }
                             const QList<int> lines = unitGrid->selectedLines();
                             QStringList ids;
                             for (int i = 0; i < lines.size(); ++i) {
                                 const QString uid = unitGrid->buffer()->keyOf(lines.at(i));
                                 if (!uid.isEmpty()) {
                                     ids.append(uid);
                                 }
                             }
                             if (ids.isEmpty()) {
                                 return;
                             }
                             QUndoStack *undo = commUndoStack(context);
                             CommTreeEditor treeEditor(store, undo);
                             if (ids.size() > 1) {
                                 undo->beginMacro(trComm("卸下 %1 台装置").arg(ids.size()));
                             }
                             for (int i = 0; i < ids.size(); ++i) {
                                 QString error;
                                 if (!treeEditor.unmountUnit(ids.at(i), &error)) {
                                     context->report(arp::studio::MessageLevel::Warning,
                                                     moduleName(), error, page->pageKey());
                                     break;
                                 }
                             }
                             if (ids.size() > 1) {
                                 undo->endMacro();
                             }
                         });
    }
    page->addTab(protocolParamTab(context, id, portBuffer), trComm("规约参数"));
    page->setExtraCheck([id](const RecordPage *p, StudioContext *ctx) {
        QVector<arp::studio::ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        CommTreeEditor snapEditor(&snapshot, nullptr);
        const QStringList mountedUnits = snapEditor.unitsOfPort(id);
        QSet<QString> unitPages;
        for (int u = 0; u < mountedUnits.size(); ++u) {
            unitPages.insert(QStringLiteral("db.unit:") + mountedUnits.at(u));
        }
        const QVector<arp::studio::ValidationIssue> issues = validateCommConfig(&snapshot);
        for (int i = 0; i < issues.size(); ++i) {
            const arp::studio::ValidationIssue &it = issues.at(i);
            if (it.pageKey == p->pageKey()) {
                out.append(it);
            } else if (unitPages.contains(it.pageKey)) {
                arp::studio::ValidationIssue local = it;
                const QString uid = it.pageKey.section(QLatin1Char(':'), 1);
                local.pageKey = p->pageKey();
                local.objectKey = QStringLiteral("RTUNITINFO:") + uid;
                out.append(local);
            }
        }
        return out;
    });
    return page;
}

arp::studio::ConfigPage *createBoardPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGSECTION"), QStringLiteral("SECTID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(key, trComm("板卡 %1").arg(cellOf(store, QStringLiteral("CFGSECTION"), id, "SECTNAME")),
                                      moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGSECTION");
    form.key = id;
    form.title = trComm("板卡参数");
    form.params.append(spec("SECTNAME", trComm("板卡名称"), arp::studio::ParamKind::Text));
    form.params.append(spec("SECTALIANAME", trComm("板卡别名"), arp::studio::ParamKind::Text));
    form.params.append(spec("SEQINNODE", trComm("节点内序号"), arp::studio::ParamKind::Integer));
    page->addForm(form);
    RecordGridSpec ports;
    ports.table = QStringLiteral("CFGCOMMPORT");
    ports.title = trComm("板上的端口");
    ports.filterColumn = QStringLiteral("SECTID");
    ports.filterValue = id;
    ports.choices.insert(QStringLiteral("IFOPENED"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("关闭")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("打开")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PORTUSAGE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(
            arp::studio::ParamChoice{QString::number(kPortUsageMonitoring), trComm("对上监控")});
        choices.append(
            arp::studio::ParamChoice{QString::number(kPortUsageAcquisition), trComm("对下采集")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PORTTYPE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(
            arp::studio::ParamChoice{QString::number(kPortTypePhysicalNet), trComm("物理网口模板")});
        choices.append(arp::studio::ParamChoice{QString::number(kPortTypeCan), QStringLiteral("CAN")});
        choices.append(
            arp::studio::ParamChoice{QString::number(kPortTypeSerial), QStringLiteral("COM")});
        choices.append(
            arp::studio::ParamChoice{QString::number(kPortTypeNetwork), QStringLiteral("ETH")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PORTPROTOCOLID"),
                         [store]() { return protocolChoices(store); });
    ports.choices.insert(QStringLiteral("IFUSEFLOATIP"), []() { return yesNoChoices(); });
    ports.choices.insert(QStringLiteral("PARAASYNSTOPBIT"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("0"), QStringLiteral("1")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), QStringLiteral("1.5")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("2"), QStringLiteral("2")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PARAASYNCHECKBIT"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QString::number(kParityNone), trComm("无")});
        choices.append(arp::studio::ParamChoice{QString::number(kParityOdd), trComm("奇")});
        choices.append(arp::studio::ParamChoice{QString::number(kParityEven), trComm("偶")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PARAASYNMODE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("异步")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("同步")});
        return choices;
    });
    ports.choices.insert(QStringLiteral("PARACANMODE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("11 位标准帧")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("29 位扩展帧")});
        return choices;
    });
    page->addGrid(ports);
    page->setExtraCheck([id](const RecordPage *p, StudioContext *ctx) {
        QVector<arp::studio::ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        CommTreeEditor snapEditor(&snapshot, nullptr);
        const QStringList boardPorts = snapEditor.portsOfBoard(id);
        QSet<QString> portPages;
        for (int i = 0; i < boardPorts.size(); ++i) {
            portPages.insert(QStringLiteral("comm.port:") + boardPorts.at(i));
        }
        const QVector<arp::studio::ValidationIssue> issues = validateCommConfig(&snapshot);
        for (int i = 0; i < issues.size(); ++i) {
            const arp::studio::ValidationIssue &it = issues.at(i);
            if (it.pageKey == p->pageKey()) {
                out.append(it);
            } else if (portPages.contains(it.pageKey)) {
                arp::studio::ValidationIssue local = it;
                const QString pid = it.pageKey.section(QLatin1Char(':'), 1);
                local.pageKey = p->pageKey();
                local.objectKey = QStringLiteral("CFGCOMMPORT:") + pid;
                out.append(local);
            }
        }
        return out;
    });
    return page;
}

arp::studio::ConfigPage *createHostPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGHOST"), QStringLiteral("ID"), id) < 0) {
        return nullptr;
    }
    // CFGHOST 是对上的主机转发（不是站内的主机），统一叫「主机转发」。
    RecordPage *page = new RecordPage(
        key,
        trComm("主机转发 %1")
            .arg(caption(cellOf(store, QStringLiteral("CFGHOST"), id, "HOSTPORTDESCRIPTION"), id)),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGHOST");
    form.key = id;
    form.title = trComm("主机转发参数");
    form.params = arp::studio::tableParamSpecs(form.table);
    tuneUpstreamForm(store, &form.params,
                     QStringList()
                         << QStringLiteral("SECTID") << QStringLiteral("MASTERPORTINSECTID"),
                     mountedPortTitle(store, false, id));
    const QString nodeAlias = cellOf(store, QStringLiteral("CFGHOST"), id, "NODEALIAID").trimmed();
    QVector<arp::studio::ParamChoice> ddChoices;
    ddChoices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("不关联转发表")});
    const QString ddTable = QStringLiteral("CFGDIAODU");
    for (int r = 0; r < store->rowCount(ddTable); ++r) {
        if (!nodeAlias.isEmpty() &&
            !arp::studio::sameKey(store->cell(ddTable, r, QStringLiteral("NODEALIAID")),
                                  nodeAlias)) {
            continue;
        }
        const QString ddno = store->cell(ddTable, r, QStringLiteral("DDNO")).trimmed();
        if (ddno.isEmpty()) {
            continue;
        }
        const QString desc = store->cell(ddTable, r, QStringLiteral("RES")).trimmed();
        ddChoices.append(arp::studio::ParamChoice{
            ddno, desc.isEmpty() ? trComm("转发表 %1").arg(ddno)
                                 : trComm("转发表 %1 · %2").arg(ddno, desc)});
    }
    for (int i = 0; i < form.params.size(); ++i) {
        arp::studio::ParamSpec &item = form.params[i];
        if (item.column == QLatin1String("DDNO")) {
            item.kind = arp::studio::ParamKind::Choice;
            item.choices = ddChoices;
            item.label = trComm("关联转发表");
        } else if (item.column == QLatin1String("FULLSCALE")) {
            item.note = trComm("归一化满码值，缺省 32767");
        } else if (item.column == QLatin1String("NETPORTPARAM")) {
            item.note = trComm("上位机数,端口,主站IP...,网关（留空不限接入地址）");
        } else if (item.column == QLatin1String("FILTERYX")) {
            item.note = trComm("遥控总允许遥信信号 ID（留空不校验）");
        } else if (item.column == QLatin1String("RESINFO")) {
            item.note = trComm("键=值; 如 SBFLAG=0;YCADDRBASE=16384");
        }
    }
    page->addForm(form);
    page->setExtraCheck([](const RecordPage *p, StudioContext *ctx) {
        QVector<arp::studio::ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QVector<arp::studio::ValidationIssue> issues = validateCommConfig(&snapshot);
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).pageKey == p->pageKey()) {
                out.append(issues.at(i));
            }
        }
        return out;
    });
    return page;
}

/* 转发表一行：按点表写 SIGTYPE、UNITID、CHANNELID（点的 SEQINNODE，遥控取 CLOSESEQINNODE）、名称，
 * 调度序号 seq。点不在点表里时返回假。 */
bool forwardRow(RecordPage *page, arp::studio::RecordGrid *grid, const QString &table,
                const QString &key, qlonglong seq, QStringList *takenKeys,
                arp::studio::RecordRow *out) {
    const StudioStore *store = page->context()->store();
    const arp::studio::TableDef *source = arp::studio::findTable(table);
    const int row = source == nullptr ? -1 : store->findRow(table, source->primaryKey, key);
    if (row < 0) {
        page->context()->report(arp::studio::MessageLevel::Warning, moduleName(),
                                trComm("信号 %1:%2 不在点表里").arg(table, key), page->pageKey());
        return false;
    }
    arp::studio::RecordBuffer *buffer = grid->buffer();
    const arp::studio::TableDef *def = buffer->definition();
    arp::studio::RecordRow values = buffer->newRow(grid->rowDefaults());
    const QString id = store->suggestId(buffer->table(), *takenKeys);
    takenKeys->append(id);
    values[def->indexOf(def->primaryKey)] = id;
    const QString nameColumn = table == QLatin1String("RTANALOG")    ? QStringLiteral("YCSIGNALNAME")
                               : table == QLatin1String("RTDIGITAL") ? QStringLiteral("YXSIGNALNAME")
                               : table == QLatin1String("RTCONTROL") ? QStringLiteral("CTRLSIGNALNAME")
                               : table == QLatin1String("RTPOWER")   ? QStringLiteral("YMSIGNALNAME")
                                                                     : QStringLiteral("YSSIGNALNAME");
    const QString unitId = store->cell(table, row, QStringLiteral("UNITID"));
    /* 信号类型与前置的约定一致（qt/src/front/include/arp/front/dispatch_convention.h）：1 遥测、2 遥信、3 遥脉、4 遥控、5 遥设。 */
    const QString sigType = table == QLatin1String("RTANALOG")    ? QStringLiteral("1")
                            : table == QLatin1String("RTDIGITAL") ? QStringLiteral("2")
                            : table == QLatin1String("RTPOWER")   ? QStringLiteral("3")
                            : table == QLatin1String("RTCONTROL") ? QStringLiteral("4")
                            : table == QLatin1String("ARPSET")    ? QStringLiteral("5")
                                                                  : QString();
    const QString seqColumnOfPoint = table == QLatin1String("RTCONTROL") ? QStringLiteral("CLOSESEQINNODE")
                                                                          : QStringLiteral("SEQINNODE");
    const struct {
        const char *column;
        QString value;
    } fills[] = {
        {"DDSEQID", QString::number(seq)},
        /* 转发行经 (UNITID, CHANNELID) 对到点表的 (UNITID, SEQINNODE)，遥控对 CLOSESEQINNODE，见
           qt/src/front/README.md。 */
        {"SIGTYPE", sigType},
        {"UNITID", unitId},
        {"CHANNELID", store->cell(table, row, seqColumnOfPoint)},
        {"CHANNELNAME", store->cell(table, row, nameColumn)},
        {"UNITNAME", cellOf(store, QStringLiteral("RTUNITINFO"), unitId, "UNITNAME")},
        {"VALIDFLAG", QStringLiteral("1")},
    };
    for (size_t i = 0; i < sizeof(fills) / sizeof(fills[0]); ++i) {
        const int column = def->indexOf(QLatin1String(fills[i].column));
        if (column >= 0) {
            values[column] = fills[i].value;
        }
    }
    *out = values;
    return true;
}

arp::studio::RecordGrid *forwardGridOf(RecordPage *page) {
    const QList<arp::studio::RecordGrid *> grids = page->grids();
    for (int i = 0; i < grids.size(); ++i) {
        if (grids.at(i)->buffer()->table() == QLatin1String("CFGDIAODUSIG")) {
            return grids.at(i);
        }
    }
    return nullptr;
}

/* 往转发表追加一批信号：调度序号 DDSEQID
 * 接着现有最大值往下编（docs/ui/studio-frame.md 4.3），一次撤销。 */
int appendForwards(RecordPage *page, arp::studio::RecordGrid *grid,
                   const QList<QPair<QString, QString> > &points) {
    if (grid == nullptr || points.isEmpty()) {
        return 0;
    }
    arp::studio::RecordBuffer *buffer = grid->buffer();
    const int seqColumn = buffer->definition()->indexOf(QStringLiteral("DDSEQID"));
    qlonglong seq = 0;
    for (int i = 0; i < buffer->count(); ++i) {
        seq = qMax(seq, buffer->value(i, seqColumn).toLongLong());
    }
    QStringList taken = buffer->keys();
    QUndoCommand *macro = new QUndoCommand(trComm("添加 %1 个转发信号").arg(points.size()));
    int added = 0;
    for (int i = 0; i < points.size(); ++i) {
        arp::studio::RecordRow values;
        if (forwardRow(page, grid, points.at(i).first, points.at(i).second, seq + 1, &taken,
                       &values)) {
            arp::studio::RecordBuffer::makeInsert(buffer, buffer->count() + added, values, macro);
            ++seq;
            ++added;
        }
    }
    if (added == 0) {
        delete macro;
        return 0;
    }
    page->undoStack()->push(macro);
    grid->focusKey(buffer->keyOf(buffer->count() - 1));
    return added;
}

/* 拖来的一个信号追加到转发表。 */
void appendForward(RecordPage *page, arp::studio::RecordGrid *grid, const QByteArray &data) {
    QString table;
    QString key;
    if (arp::studio::parseSignalMimeData(data, &table, &key)) {
        appendForwards(page, grid, QList<QPair<QString, QString> >() << qMakePair(table, key));
    }
}

arp::studio::ConfigPage *createDispatchPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGDIAODU"), QStringLiteral("DIAODUID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, trComm("调度转发 %1").arg(caption(cellOf(store, QStringLiteral("CFGDIAODU"), id, "RES"), id)),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGDIAODU");
    form.key = id;
    form.title = trComm("转发参数");
    form.params = arp::studio::tableParamSpecs(form.table);
    tuneUpstreamForm(store, &form.params,
                     QStringList()
                         << QStringLiteral("SECTALIAID") << QStringLiteral("SLAVEPORTINSECTID"),
                     mountedPortTitle(store, true, id));
    page->addForm(form);
    RecordGridSpec signalsSpec;
    signalsSpec.table = QStringLiteral("CFGDIAODUSIG");
    signalsSpec.title = trComm("转发表");
    signalsSpec.filterColumn = QStringLiteral("DDNO");
    signalsSpec.filterValue = cellOf(store, QStringLiteral("CFGDIAODU"), id, "DDNO");
    signalsSpec.extraFilters.append(
        qMakePair(QStringLiteral("NODEALIAID"), cellOf(store, QStringLiteral("CFGDIAODU"), id, "NODEALIAID")));
    signalsSpec.defaults.insert(QStringLiteral("SITEID"), cellOf(store, QStringLiteral("CFGDIAODU"), id, "SITEID"));
    // 信号类型与前置的约定一致：1 遥测、2 遥信、3 遥脉、4 遥控、5 遥设。
    signalsSpec.choices.insert(QStringLiteral("SIGTYPE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("遥测")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("2"), trComm("遥信")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("3"), trComm("遥脉")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("4"), trComm("遥控")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("5"), trComm("遥设")});
        return choices;
    });
    signalsSpec.choices.insert(QStringLiteral("SIGSUBTYPE"), []() {
        QVector<arp::studio::ParamChoice> choices;
        choices.append(arp::studio::ParamChoice{QStringLiteral("0"), trComm("短浮点")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("1"), trComm("归一化")});
        choices.append(arp::studio::ParamChoice{QStringLiteral("2"), trComm("标度化")});
        return choices;
    });
    signalsSpec.choices.insert(QStringLiteral("YXSOETRANSFER"), []() { return yesNoChoices(); });
    signalsSpec.choices.insert(QStringLiteral("VALIDFLAG"), []() { return yesNoChoices(); });
    signalsSpec.choices.insert(QStringLiteral("LOCKSVG"), []() { return yesNoChoices(); });
    arp::studio::RecordGrid *grid = page->addGrid(signalsSpec);
    grid->acceptDrops(QLatin1String(arp::studio::kSignalMimeType),
                      [page, grid](const QByteArray &data) { appendForward(page, grid, data); });
    // 批量组表：按厂站、间隔、装置多选，不用一个个拖。
    QAction *batch = page->recordToolBar()->addAction(
        arp::ui::Icons::icon(arp::ui::IconKind::Import), trComm("批量添加信号…"));
    batch->setObjectName(QStringLiteral("comm.dd.batchAdd"));
    QObject::connect(batch, &QAction::triggered, page, [page, grid]() {
        if (!page->isEditable()) {
            return;
        }
        BatchForwardDialog dialog(page->context()->store(), page);
        if (dialog.exec() == QDialog::Accepted) {
            appendForwards(page, grid, dialog.picked());
        }
    });
    page->setExtraCheck([](const RecordPage *p, StudioContext *ctx) {
        QVector<arp::studio::ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QVector<arp::studio::ValidationIssue> issues = validateCommConfig(&snapshot);
        for (int i = 0; i < issues.size(); ++i) {
            if (issues.at(i).pageKey == p->pageKey()) {
                out.append(issues.at(i));
            }
        }
        return out;
    });
    return page;
}

}  // namespace

int appendForwardSignals(arp::studio::RecordPage *page,
                         const QList<QPair<QString, QString> > &points) {
    return page == nullptr ? 0 : appendForwards(page, forwardGridOf(page), points);
}

void registerStudio(arp::studio::StudioRegistry *registry) {
    registry->addSection(arp::studio::SectionOrder::kComm, new CommSection);
    registry->addPageFactory(QStringLiteral("comm.node"), createNodePage);
    registry->addPageFactory(QStringLiteral("comm.port"), createPortPage);
    registry->addPageFactory(QStringLiteral("comm.board"), createBoardPage);
    registry->addPageFactory(QStringLiteral("comm.host"), createHostPage);
    registry->addPageFactory(QStringLiteral("comm.dd"), createDispatchPage);
    registry->addFullCheck(arp::studio::SectionOrder::kComm, [](StudioContext *context) {
        if (context == nullptr || context->checkStore() == nullptr) {
            return;
        }
        arp::studio::reportValidationIssues(context, moduleName(),
                                            validateCommConfig(context->checkStore()),
                                            trComm("通讯配置校验通过，未发现问题"));
    });
    registry->addRepairHook(arp::studio::SectionOrder::kComm, [](StudioContext *context) {
        if (context == nullptr || context->store() == nullptr) {
            return false;
        }
        CommRepairReport report;
        QString error;
        if (!repairCommConfig(context->store(), &report, &error)) {
            context->report(arp::studio::MessageLevel::Error, moduleName(),
                            trComm("通讯配置自动修复失败：%1").arg(error));
            return false;
        }
        context->report(
            arp::studio::MessageLevel::Info, moduleName(),
            trComm("通讯配置自动修复完成：纠偏转发通道号 %1 处，同步测点名称 %2 处，重算转发表计数 %3 处")
                .arg(report.channelIdRepaired)
                .arg(report.namesRefreshed)
                .arg(report.dispatchCountsUpdated));
        return true;
    });
}

}  // namespace commcfg
}  // namespace arp
