#include "sequence_section.h"

#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_page.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "database_pages.h"
#include "studio_ui.h"

#include <QTreeWidget>

namespace arp {
namespace studio {

namespace {

QString moduleName() {
    return StudioUi::tr("程序化操作组态");
}

QString keyOf(const QString &pageKey) {
    return pageKey.section(QLatin1Char(':'), 1);
}

class SequenceNavigator : public NavigatorTree {
public:
    SequenceNavigator(StudioContext *context, QWidget *parent)
        : NavigatorTree(context, parent), m_context(context) {
        setObjectName(QStringLiteral("nav.sequence"));
        connect(context->store(), &StudioStore::changed, this, [this]() { rebuild(); });
        rebuild();
        for (int i = 0; i < tree()->topLevelItemCount(); ++i) {
            tree()->topLevelItem(i)->setExpanded(true);
        }
    }

private:
    void rebuild() {
        StudioStore *store = m_context->store();
        beginRebuild();
        QTreeWidgetItem *tickets = addNode(nullptr, StudioUi::tr("操作票"), QStringLiteral("seq.tickets"));
        for (int r = 0; r < store->rowCount(QStringLiteral("SEQCTRLTICKET")); ++r) {
            const QString id = store->cell(QStringLiteral("SEQCTRLTICKET"), r, QStringLiteral("SEQCTRLTICKETID"));
            addNode(tickets, recordCaption(store, QStringLiteral("SEQCTRLTICKET"), id,
                                           QStringLiteral("SEQCTRLTICKETNAME")),
                    QStringLiteral("seq.ticket:") + id);
        }
        QTreeWidgetItem *groups = addNode(nullptr, StudioUi::tr("设备状态组"), QStringLiteral("seq.groups"));
        for (int r = 0; r < store->rowCount(QStringLiteral("SEQDEVSTATUSGROUP")); ++r) {
            const QString id =
                store->cell(QStringLiteral("SEQDEVSTATUSGROUP"), r, QStringLiteral("DEVSTATUSGROUPID"));
            addNode(groups, recordCaption(store, QStringLiteral("SEQDEVSTATUSGROUP"), id,
                                          QStringLiteral("DEVSTATUSGROUPNAME")),
                    QStringLiteral("seq.group:") + id);
        }
        endRebuild();
    }

    StudioContext *m_context;
};

ConfigPage *createListPage(const QString &key, StudioContext *context, QWidget *parent) {
    const bool tickets = key == QLatin1String("seq.tickets");
    RecordPage *page = new RecordPage(key, tickets ? StudioUi::tr("操作票列表") : StudioUi::tr("设备状态组"),
                                      moduleName(), context, parent);
    RecordGridSpec grid;
    grid.table = tickets ? QStringLiteral("SEQCTRLTICKET") : QStringLiteral("SEQDEVSTATUSGROUP");
    page->addGrid(grid);
    return page;
}

ConfigPage *createTicketPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("SEQCTRLTICKET"), QStringLiteral("SEQCTRLTICKETID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("操作票 %1").arg(recordCaption(store, QStringLiteral("SEQCTRLTICKET"), id,
                                                           QStringLiteral("SEQCTRLTICKETNAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("SEQCTRLTICKET");
    form.key = id;
    form.title = StudioUi::tr("操作票");
    form.params = tableParamSpecs(form.table);
    page->addForm(form);
    RecordGridSpec items;
    items.table = QStringLiteral("SEQCTRLTICKETITEM");
    items.title = StudioUi::tr("票项");
    items.filterColumn = QStringLiteral("SEQCTRLTICKETID");
    items.filterValue = id;
    page->addGrid(items);
    page->setNote(StudioUi::tr("票项按 SEQCTRLTICKETITEMNO 排步骤；对象是 DEVICEID，目标状态是 STATUSAFTEROPER，"
                               "执行、确认条件是 EXECUTECONDITIONID、CONFIRMCONDITIONID。"));
    return page;
}

ConfigPage *createGroupPage(const QString &key, StudioContext *context, QWidget *parent) {
    const QString id = keyOf(key);
    StudioStore *store = context->store();
    if (store->findRow(QStringLiteral("SEQDEVSTATUSGROUP"), QStringLiteral("DEVSTATUSGROUPID"), id) < 0) {
        return nullptr;
    }
    RecordPage *page = new RecordPage(
        key, StudioUi::tr("状态组 %1").arg(recordCaption(store, QStringLiteral("SEQDEVSTATUSGROUP"), id,
                                                           QStringLiteral("DEVSTATUSGROUPNAME"))),
        moduleName(), context, parent);
    RecordFormSpec form;
    form.table = QStringLiteral("SEQDEVSTATUSGROUP");
    form.key = id;
    form.title = StudioUi::tr("状态组");
    form.params = tableParamSpecs(form.table);
    page->addForm(form);
    RecordGridSpec states;
    states.table = QStringLiteral("SEQDEVSTATUS");
    states.title = StudioUi::tr("设备状态");
    states.filterColumn = QStringLiteral("DEVSTATUSGROUPID");
    states.filterValue = id;
    page->addGrid(states);
    return page;
}

}  // namespace

QString SequenceSection::title() const {
    return StudioUi::tr("程序化操作组态");
}

QWidget *SequenceSection::createWidget(StudioContext *context, QWidget *parent) {
    return new SequenceNavigator(context, parent);
}

QString SequenceSection::selectedPageKey(QWidget *widget) const {
    NavigatorTree *tree = static_cast<NavigatorTree *>(widget);
    return tree == nullptr ? QString() : tree->selectedPageKey();
}

void registerSequencePages(StudioRegistry *registry) {
    registry->addPageFactory(QStringLiteral("seq.tickets"), createListPage);
    registry->addPageFactory(QStringLiteral("seq.groups"), createListPage);
    registry->addPageFactory(QStringLiteral("seq.ticket"), createTicketPage);
    registry->addPageFactory(QStringLiteral("seq.group"), createGroupPage);
}

}  // namespace studio
}  // namespace arp
