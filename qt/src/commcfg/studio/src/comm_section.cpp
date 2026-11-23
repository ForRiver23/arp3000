#include "arp/commcfg/register_studio.h"

#include "arp/studio/drag_mime.h"
#include "arp/studio/navigator_section.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"

#include "arp/commcfg/comm_tree_editor.h"

#include "comm_conventions.h"

#include <QCoreApplication>
#include <QDropEvent>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QTreeWidget>
#include <QUndoStack>

#include <cstddef>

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

QString portKindName(PortKind kind) {
    switch (kind) {
        case PortKind::Serial:
            return trComm("串口");
        case PortKind::Network:
            return trComm("网卡");
        case PortKind::Can:
            return trComm("CAN 口");
        default:
            return trComm("端口");
    }
}

QString protocolName(const StudioStore *store, const QString &protocolId) {
    const int row = store->findRow(QStringLiteral("PROTOCOLS"), QStringLiteral("PROTOCOLID"), protocolId);
    return row < 0 ? trComm("未选规约") : store->cell(QStringLiteral("PROTOCOLS"), row, QStringLiteral("PROTOCOLNAME"));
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
            const bool ok = drop->mimeData()->hasFormat(QLatin1String(kCommItemMime))
                            && !portOfItem(tree()->itemAt(drop->pos())).isEmpty();
            ok ? drop->acceptProposedAction() : drop->ignore();
            return true;
        }
        if (event->type() == QEvent::Drop) {
            QDropEvent *drop = static_cast<QDropEvent *>(event);
            const QString portId = portOfItem(tree()->itemAt(drop->pos()));
            const QString data = QString::fromUtf8(drop->mimeData()->data(QLatin1String(kCommItemMime)));
            if (!portId.isEmpty()) {
                mountOnPort(data, portId);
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

    void addUnit(QTreeWidgetItem *parent, const QString &unitId, const QString &portId) {
        addLeaf(parent, caption(cellOf(m_context->store(), QStringLiteral("RTUNITINFO"), unitId, "UNITNAME"), unitId),
                QStringLiteral("db.unit:") + unitId, QStringLiteral("comm.unit:%1:%2").arg(portId, unitId),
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

    void addPort(QTreeWidgetItem *parent, const QString &portId) {
        const StudioStore *store = m_context->store();
        const QString table = QStringLiteral("CFGCOMMPORT");
        const bool monitoring = m_editor.portUse(portId) == PortUse::Monitoring;
        const QString text = trComm("%1 %2 %3 · %4 · %5")
                                 .arg(portKindName(m_editor.portKind(portId)),
                                      cellOf(store, table, portId, "PORTINSECTID"),
                                      cellOf(store, table, portId, "PORTNAME"),
                                      protocolName(store, cellOf(store, table, portId, "PORTPROTOCOLID")),
                                      monitoring ? trComm("监控") : trComm("采集"));
        QTreeWidgetItem *port = addNode(parent, text, QStringLiteral("comm.port:") + portId,
                                        QStringLiteral("comm.portnode:") + portId);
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
        const QString nodes = QStringLiteral("RTNODEINFO");
        beginRebuild();
        QTreeWidgetItem *root = addNode(nullptr, trComm("通讯节点"), QString(), QStringLiteral("comm.root.nodes"));
        const QStringList aliases = m_editor.nodeAliases();
        for (int n = 0; n < aliases.size(); ++n) {
            const int row = store->findRow(nodes, QStringLiteral("NODEALIAID"), aliases.at(n));
            const QString nodeId = store->cell(nodes, row, QStringLiteral("NODEID"));
            QTreeWidgetItem *node = addNode(root, caption(store->cell(nodes, row, QStringLiteral("NODENAME")), nodeId),
                                            QStringLiteral("comm.node:") + nodeId,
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
            menu->addAction(trComm("增加%1").arg(portKindName(kind)), [this, sectId, kind]() {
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
            if (QMessageBox::question(this, trComm("删除板卡"), question) == QMessageBox::Yes) {
                QString error;
                run(m_editor.removeBoard(sectId, &error), error);
            }
        });
    }

    void addPortMenu(QMenu *menu, const QString &portId) {
        if (m_editor.portUse(portId) == PortUse::Acquisition) {
            QMenu *mount = menu->addMenu(trComm("挂装置"));
            const QStringList units = m_editor.unitsWithoutPort();
            for (int i = 0; i < units.size(); ++i) {
                const QString unitId = units.at(i);
                mount->addAction(caption(cellOf(m_context->store(), QStringLiteral("RTUNITINFO"), unitId, "UNITNAME"), unitId),
                                 [this, unitId, portId]() {
                                     QString error;
                                     run(m_editor.mountUnit(unitId, portId, &error), error);
                                 });
            }
            mount->setEnabled(!units.isEmpty());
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
        } else if (key.startsWith(QLatin1String("comm.unit:")) && !id.isEmpty()) {
            const QString unitId = key.section(QLatin1Char(':'), 2);
            menu.addAction(trComm("从端口卸下"), [this, unitId]() {
                QString error;
                run(m_editor.unmountUnit(unitId, &error), error);
            });
        }
        QUndoStack *undo = commUndoStack(m_context);
        menu.addSeparator();
        QAction *undoAction = menu.addAction(trComm("撤销 %1").arg(undo->undoText()), undo, SLOT(undo()));
        undoAction->setEnabled(undo->canUndo());
        QAction *redoAction = menu.addAction(trComm("重做 %1").arg(undo->redoText()), undo, SLOT(redo()));
        redoAction->setEnabled(undo->canRedo());
        for (int i = 0; i < menu.actions().size(); ++i) {
            menu.actions().at(i)->setEnabled(menu.actions().at(i)->isEnabled() && canEdit);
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

arp::studio::ConfigPage *createNodePage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("RTNODEINFO"), QStringLiteral("NODEID"), id) < 0) {
        return nullptr;
    }
    const QString alias = cellOf(store, QStringLiteral("RTNODEINFO"), id, "NODEALIAID");
    RecordPage *page = new RecordPage(
        key, trComm("通讯节点 %1").arg(caption(cellOf(store, QStringLiteral("RTNODEINFO"), id, "NODENAME"), id)),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("RTNODEINFO");
    form.key = id;
    form.title = trComm("节点参数");
    form.params = arp::studio::nodeParamSpecs();
    page->addForm(form);
    RecordGridSpec ports;
    ports.table = QStringLiteral("CFGCOMMPORT");
    ports.title = trComm("通讯口");
    ports.filterColumn = QStringLiteral("NODEALIAID");
    ports.filterValue = alias;
    page->addGrid(ports);
    RecordGridSpec hosts;
    hosts.table = QStringLiteral("CFGHOST");
    hosts.title = trComm("主机");
    hosts.filterColumn = QStringLiteral("NODEALIAID");
    hosts.filterValue = alias;
    page->addGrid(hosts);
    return page;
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

// 端口页的参数：按端口种类只列用得上的项。规约下拉来自规约目录。
QVector<arp::studio::ParamSpec> portParams(PortKind kind, const StudioStore *store) {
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
    if (kind == PortKind::Serial) {
        params.append(choice("PARAASYNBAUD", trComm("波特率"),
                             QStringList() << QStringLiteral("1200") << QStringLiteral("2400") << QStringLiteral("4800")
                                           << QStringLiteral("9600") << QStringLiteral("19200") << QStringLiteral("38400")
                                           << QStringLiteral("57600") << QStringLiteral("115200"),
                             QStringList() << QStringLiteral("1200") << QStringLiteral("2400") << QStringLiteral("4800")
                                           << QStringLiteral("9600") << QStringLiteral("19200") << QStringLiteral("38400")
                                           << QStringLiteral("57600") << QStringLiteral("115200")));
        params.append(choice("PARAASYNDATABIT", trComm("数据位"), QStringList() << QStringLiteral("7") << QStringLiteral("8"),
                             QStringList() << QStringLiteral("7") << QStringLiteral("8")));
        params.append(choice("PARAASYNSTOPBIT", trComm("停止位"), QStringList() << QStringLiteral("1") << QStringLiteral("2"),
                             QStringList() << QStringLiteral("1") << QStringLiteral("2")));
        params.append(choice("PARAASYNCHECKBIT", trComm("校验"),
                             QStringList() << QString::number(kParityNone) << QString::number(kParityOdd)
                                           << QString::number(kParityEven),
                             QStringList() << trComm("无") << trComm("奇") << trComm("偶")));
        params.append(spec("PARAASYNMODE", trComm("串口模式"), ParamKind::Integer));
    } else if (kind == PortKind::Network) {
        params.append(spec("PARANETADDR", trComm("A 网地址"), ParamKind::Text));
        params.append(spec("PARANETADDRB", trComm("B 网地址"), ParamKind::Text));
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
        params.append(spec("PARACANSPEED", trComm("速率"), ParamKind::Integer, trComm("比特每秒")));
    }
    return params;
}

// 规约参数页签：表里没有列的规约参数，写进端口的附加信息（「键=值」），经通讯组态的撤销栈。
QWidget *protocolParamTab(StudioContext *context, const QString &portId) {
    struct Item {
        const char *key;
        const char *label;
        const char *hint;
    };
    static const Item kItems[] = {
        {"ISOLATION", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "隔离方式"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "NONE 无隔离，FORWARD 正向隔离")},
        {"GIPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "总召唤周期"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，空为缺省")},
        {"CIPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "电能召唤周期"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，空为缺省")},
        {"CSPERIOD", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "对时周期"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，0 不发，空为缺省")},
        {"QCC", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "电能召唤限定词"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "0..255，空为 5")},
        {"CP56TIMEBASE", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "时标基准"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "UTC 或 LOCAL（北京时间）")},
        {"ONEWAYTIMEOUT", QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "单向接收中断判定"), QT_TRANSLATE_NOOP("arp::commcfg::CommSection", "秒，空为 180")},
    };
    QWidget *tab = new QWidget;
    QFormLayout *layout = new QFormLayout(tab);
    CommTreeEditor *editor = new CommTreeEditor(context->store(), commUndoStack(context));
    QObject::connect(tab, &QObject::destroyed, [editor]() { delete editor; });
    for (std::size_t i = 0; i < sizeof(kItems) / sizeof(kItems[0]); ++i) {
        const QString key = QLatin1String(kItems[i].key);
        QLineEdit *edit = new QLineEdit(editor->protocolParam(portId, key));
        edit->setObjectName(QStringLiteral("comm.param.") + key);
        edit->setPlaceholderText(trComm(kItems[i].hint));
        edit->setEnabled(context->canEdit());
        QObject::connect(edit, &QLineEdit::editingFinished, [context, editor, portId, key, edit]() {
            if (edit->text().trimmed() == editor->protocolParam(portId, key)) {
                return;
            }
            QString error;
            if (!editor->setProtocolParam(portId, key, edit->text(), &error)) {
                context->report(arp::studio::MessageLevel::Warning, moduleName(), error);
                edit->setText(editor->protocolParam(portId, key));
            }
        });
        QObject::connect(context->store(), &StudioStore::changed, edit, [editor, portId, key, edit]() {
            const QString current = editor->protocolParam(portId, key);
            if (edit->text() != current) {
                edit->setText(current);
            }
        });
        QObject::connect(context, &StudioContext::sessionChanged, edit, [context, edit]() {
            edit->setEnabled(context->canEdit());
        });
        layout->addRow(trComm(kItems[i].label), edit);
    }
    layout->addRow(new QLabel(trComm("前置机本机配置里写了同一项时，以本机为准。")));
    return tab;
}

arp::studio::ConfigPage *createPortPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), id) < 0) {
        return nullptr;
    }
    CommTreeEditor editor(store, commUndoStack(context));
    const PortKind kind = editor.portKind(id);
    RecordPage *page = new RecordPage(
        key, trComm("%1 %2").arg(portKindName(kind), caption(cellOf(store, QStringLiteral("CFGCOMMPORT"), id, "PORTNAME"), id)),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGCOMMPORT");
    form.key = id;
    form.title = trComm("端口参数");
    form.params = portParams(kind, store);
    page->addForm(form);
    if (editor.portUse(id) == PortUse::Acquisition) {
        RecordGridSpec units;
        units.table = QStringLiteral("RTUNITINFO");
        units.title = trComm("端口上的装置");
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
        page->addGrid(units);
    }
    page->addTab(protocolParamTab(context, id), trComm("规约参数"));
    page->setNote(editor.portUse(id) == PortUse::Acquisition
                      ? trComm("采集口（对下）：在通讯组态树里把装置拖到端口上挂接。")
                      : trComm("监控口（对上）：在通讯组态树里右键新建调度通道或主机转发。"));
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
    page->addGrid(ports);
    page->setNote(trComm("增删端口在通讯组态树里右键板卡。"));
    return page;
}

arp::studio::ConfigPage *createHostPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGHOST"), QStringLiteral("ID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(key, trComm("主机 %1").arg(id), moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGHOST");
    form.key = id;
    form.title = trComm("主机参数");
    form.params = arp::studio::tableParamSpecs(form.table);
    page->addForm(form);
    return page;
}

/* 把拖来的一个信号追加到转发表：调度序号 DDSEQID 接着现有最大值往下编（docs/ui/studio-frame.md 4.3）。 */
void appendForward(RecordPage *page, arp::studio::RecordGrid *grid, const QByteArray &data) {
    QString table;
    QString key;
    if (!arp::studio::parseSignalMimeData(data, &table, &key)) {
        return;
    }
    const StudioStore *store = page->context()->store();
    const arp::studio::TableDef *source = arp::studio::findTable(table);
    const int row = source == nullptr ? -1 : store->findRow(table, source->primaryKey, key);
    if (row < 0) {
        page->context()->report(arp::studio::MessageLevel::Warning, moduleName(),
                                trComm("信号 %1:%2 不在点表里").arg(table, key), page->pageKey());
        return;
    }
    arp::studio::RecordBuffer *buffer = grid->buffer();
    const arp::studio::TableDef *def = buffer->definition();
    const int seqColumn = def->indexOf(QStringLiteral("DDSEQID"));
    qlonglong seq = 0;
    for (int i = 0; i < buffer->count(); ++i) {
        seq = qMax(seq, buffer->value(i, seqColumn).toLongLong());
    }
    arp::studio::RecordRow values = buffer->newRow(grid->rowDefaults());
    const QString nameColumn = table == QLatin1String("RTANALOG")    ? QStringLiteral("YCSIGNALNAME")
                               : table == QLatin1String("RTDIGITAL") ? QStringLiteral("YXSIGNALNAME")
                               : table == QLatin1String("RTCONTROL") ? QStringLiteral("CTRLSIGNALNAME")
                               : table == QLatin1String("RTPOWER")   ? QStringLiteral("YMSIGNALNAME")
                                                                     : QStringLiteral("YSSIGNALNAME");
    const QString unitId = store->cell(table, row, QStringLiteral("UNITID"));
    /* 信号类型与前置的约定一致（qt/src/front/include/arp/front/dispatch_convention.h）：1 遥测、2 遥信、3 遥脉、4 遥控。 */
    const QString sigType = table == QLatin1String("RTANALOG")    ? QStringLiteral("1")
                            : table == QLatin1String("RTDIGITAL") ? QStringLiteral("2")
                            : table == QLatin1String("RTPOWER")   ? QStringLiteral("3")
                            : table == QLatin1String("RTCONTROL") ? QStringLiteral("4")
                                                                  : QString();
    const QString seqColumnOfPoint = table == QLatin1String("RTCONTROL") ? QStringLiteral("CLOSESEQINNODE")
                                                                          : QStringLiteral("SEQINNODE");
    const struct {
        const char *column;
        QString value;
    } fills[] = {
        {"DDSEQID", QString::number(seq + 1)},
        /* 转发行经 (UNITID, CHANNELID) 对到点表的 (UNITID, SEQINNODE)，遥控对 CLOSESEQINNODE，见 qt/src/front/README.md。 */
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
    page->undoStack()->push(arp::studio::RecordBuffer::makeInsert(buffer, buffer->count(), values));
    grid->focusKey(buffer->keyOf(buffer->count() - 1));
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
    page->addForm(form);
    RecordGridSpec signalsSpec;
    signalsSpec.table = QStringLiteral("CFGDIAODUSIG");
    signalsSpec.title = trComm("转发表");
    signalsSpec.filterColumn = QStringLiteral("DDNO");
    signalsSpec.filterValue = cellOf(store, QStringLiteral("CFGDIAODU"), id, "DDNO");
    signalsSpec.extraFilters.append(
        qMakePair(QStringLiteral("NODEALIAID"), cellOf(store, QStringLiteral("CFGDIAODU"), id, "NODEALIAID")));
    signalsSpec.defaults.insert(QStringLiteral("SITEID"), cellOf(store, QStringLiteral("CFGDIAODU"), id, "SITEID"));
    arp::studio::RecordGrid *grid = page->addGrid(signalsSpec);
    grid->acceptDrops(QLatin1String(arp::studio::kSignalMimeType),
                      [page, grid](const QByteArray &data) { appendForward(page, grid, data); });
    page->setNote(trComm("把「图形组态 → 信号」里的点拖进转发表，调度序号自动往下编。"));
    return page;
}

}  // namespace

void registerStudio(arp::studio::StudioRegistry *registry) {
    registry->addSection(arp::studio::SectionOrder::kComm, new CommSection);
    registry->addPageFactory(QStringLiteral("comm.node"), createNodePage);
    registry->addPageFactory(QStringLiteral("comm.port"), createPortPage);
    registry->addPageFactory(QStringLiteral("comm.board"), createBoardPage);
    registry->addPageFactory(QStringLiteral("comm.host"), createHostPage);
    registry->addPageFactory(QStringLiteral("comm.dd"), createDispatchPage);
}

}  // namespace commcfg
}  // namespace arp
