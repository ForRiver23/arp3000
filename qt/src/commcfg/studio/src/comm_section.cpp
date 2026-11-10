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

#include <QCoreApplication>
#include <QTreeWidget>
#include <QUndoStack>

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

QString caption(const QString &name, const QString &id) {
    return name.trimmed().isEmpty() ? id : trComm("%1（%2）").arg(name.trimmed(), id);
}

class CommNavigator : public arp::studio::NavigatorTree {
public:
    CommNavigator(StudioContext *context, QWidget *parent) : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.comm"));
        connect(context->store(), &StudioStore::changed, this, [this]() { rebuild(); });
        rebuild();
        for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
            tree()->topLevelItem(i)->setExpanded(true);
        }
    }

private:
    void rebuild() {
        const StudioStore *store = m_context->store();
        const QString nodes = QStringLiteral("RTNODEINFO");
        const QString ports = QStringLiteral("CFGCOMMPORT");
        const QString units = QStringLiteral("RTUNITINFO");
        const QString hosts = QStringLiteral("CFGHOST");
        beginRebuild();
        QTreeWidgetItem *root = addNode(nullptr, trComm("通讯节点"), QString(), QStringLiteral("comm.root.nodes"));
        for (int n = 0; n < store->rowCount(nodes); ++n) {
            const QString nodeId = store->cell(nodes, n, QStringLiteral("NODEID"));
            const QString alias = store->cell(nodes, n, QStringLiteral("NODEALIAID"));
            QTreeWidgetItem *node = addNode(root, caption(store->cell(nodes, n, QStringLiteral("NODENAME")), nodeId),
                                            QStringLiteral("comm.node:") + nodeId);
            for (int p = 0; p < store->rowCount(ports); ++p) {
                if (!arp::studio::sameKey(store->cell(ports, p, QStringLiteral("NODEALIAID")), alias)) {
                    continue;
                }
                const QString portId = store->cell(ports, p, QStringLiteral("PORTID"));
                const QString inSect = store->cell(ports, p, QStringLiteral("PORTINSECTID"));
                QTreeWidgetItem *port = addNode(
                    node, trComm("通讯口 %1").arg(caption(store->cell(ports, p, QStringLiteral("PORTNAME")), portId)),
                    QStringLiteral("comm.port:") + portId);
                for (int u = 0; u < store->rowCount(units); ++u) {
                    if (arp::studio::sameKey(store->cell(units, u, QStringLiteral("NODEALIAID")), alias) &&
                        arp::studio::sameKey(store->cell(units, u, QStringLiteral("MAINPORTINSECTID")), inSect)) {
                        const QString unitId = store->cell(units, u, QStringLiteral("UNITID"));
                        addNode(port, caption(store->cell(units, u, QStringLiteral("UNITNAME")), unitId),
                                QStringLiteral("db.unit:") + unitId, QStringLiteral("comm.unit:%1:%2").arg(portId, unitId));
                    }
                }
            }
            for (int h = 0; h < store->rowCount(hosts); ++h) {
                if (arp::studio::sameKey(store->cell(hosts, h, QStringLiteral("NODEALIAID")), alias)) {
                    const QString hostId = store->cell(hosts, h, QStringLiteral("ID"));
                    addNode(node,
                            trComm("主机 %1").arg(caption(store->cell(hosts, h, QStringLiteral("HOSTPORTDESCRIPTION")), hostId)),
                            QStringLiteral("comm.host:") + hostId);
                }
            }
        }
        const QString dispatch = QStringLiteral("CFGDIAODU");
        QTreeWidgetItem *dd = addNode(nullptr, trComm("调度转发"), QString(), QStringLiteral("comm.root.dispatch"));
        for (int d = 0; d < store->rowCount(dispatch); ++d) {
            const QString id = store->cell(dispatch, d, QStringLiteral("DIAODUID"));
            addNode(dd, trComm("调度 %1").arg(caption(store->cell(dispatch, d, QStringLiteral("RES")), id)),
                    QStringLiteral("comm.dd:") + id);
        }
        endRebuild();
    }

    StudioContext *m_context;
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

arp::studio::ConfigPage *createPortPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, trComm("通讯口 %1").arg(caption(cellOf(store, QStringLiteral("CFGCOMMPORT"), id, "PORTNAME"), id)),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("CFGCOMMPORT");
    form.key = id;
    form.title = trComm("通讯口参数");
    form.params = arp::studio::tableParamSpecs(form.table);
    page->addForm(form);
    RecordGridSpec units;
    units.table = QStringLiteral("RTUNITINFO");
    units.title = trComm("端口上的装置");
    units.filterColumn = QStringLiteral("NODEALIAID");
    units.filterValue = cellOf(store, QStringLiteral("CFGCOMMPORT"), id, "NODEALIAID");
    units.extraFilters.append(qMakePair(QStringLiteral("MAINPORTINSECTID"),
                                        cellOf(store, QStringLiteral("CFGCOMMPORT"), id, "PORTINSECTID")));
    page->addGrid(units);
    RecordGridSpec protocols;
    protocols.table = QStringLiteral("PROTOCOLS");
    protocols.title = trComm("规约");
    page->addGrid(protocols);
    page->setNote(trComm("端口规约号 PORTPROTOCOLID 对「规约」页的 PROTOCOLID。串口参数是 PARAASYN*，网口参数是 PARANET*。"));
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
    const struct {
        const char *column;
        QString value;
    } fills[] = {
        {"DDSEQID", QString::number(seq + 1)},
        /* 转发行经 (UNITID, CHANNELID) 对到点表的 (UNITID, SEQINNODE)，见 qt/src/front/README.md。 */
        {"UNITID", unitId},
        {"CHANNELID", store->cell(table, row, QStringLiteral("SEQINNODE"))},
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
    registry->addPageFactory(QStringLiteral("comm.host"), createHostPage);
    registry->addPageFactory(QStringLiteral("comm.dd"), createDispatchPage);
}

}  // namespace commcfg
}  // namespace arp
