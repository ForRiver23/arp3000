#include "sequence_section.h"

#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_registry.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "database_pages.h"
#include "studio_ui.h"

#include <QHash>
#include <QSet>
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

QString normIntKey(const QString &raw, bool *okOut = nullptr) {
    bool ok = false;
    const QString canon = canonicalInteger(raw.trimmed(), &ok);
    if (okOut != nullptr) {
        *okOut = ok && !canon.isEmpty();
    }
    return (ok && !canon.isEmpty()) ? canon : raw.trimmed();
}

qint64 parseIntCell(const StudioStore *store, const QString &table, int row, const char *col,
                    qint64 fallback = 0) {
    bool ok = false;
    const QString canon = canonicalInteger(store->cell(table, row, QLatin1String(col)), &ok);
    if (!ok || canon.isEmpty()) {
        return fallback;
    }
    const qint64 val = canon.toLongLong(&ok);
    return ok ? val : fallback;
}

QSet<QString> collectPkSet(const StudioStore *store, const char *table) {
    const QString t = QLatin1String(table);
    QSet<QString> set;
    for (int r = 0; r < store->rowCount(t); ++r) {
        const QString pk = normIntKey(store->primaryKeyOf(t, r));
        if (!pk.isEmpty()) {
            set.insert(pk);
        }
    }
    return set;
}

void pushSeqIssue(QVector<ValidationIssue> *out, MessageLevel level, const char *ruleId,
                  const QString &text, const QString &pageKey, const QString &objectKey) {
    ValidationIssue it;
    it.level = level;
    it.ruleId = QLatin1String(ruleId);
    it.module = moduleName();
    it.text = text;
    it.pageKey = pageKey;
    it.objectKey = objectKey;
    out->append(it);
}

int parseSettingGroupFromItem(const QString &additionalInfo, qint64 operType) {
    const QString text = additionalInfo.trimmed();
    if (!text.isEmpty()) {
        const QStringList parts = text.split(QLatin1Char(';'));
        for (int i = 0; i < parts.size(); ++i) {
            const QString part = parts.at(i).trimmed();
            if (part.startsWith(QLatin1String("sg="), Qt::CaseInsensitive) ||
                part.startsWith(QLatin1String("group="), Qt::CaseInsensitive)) {
                bool ok = false;
                const int v = part.section(QLatin1Char('='), 1).trimmed().toInt(&ok);
                return ok ? v : 0;
            }
        }
        bool ok = false;
        const int direct = text.toInt(&ok);
        if (ok) {
            return direct;
        }
    }
    return static_cast<int>(operType);
}

QVector<ValidationIssue> validateSequenceConfig(const StudioStore *store) {
    QVector<ValidationIssue> issues;
    if (store == nullptr) {
        return issues;
    }

    const QSet<QString> siteKeys = collectPkSet(store, "CFGSITE");
    const QSet<QString> bayKeys = collectPkSet(store, "CFGBAY");
    const QSet<QString> unitKeys = collectPkSet(store, "RTUNITINFO");
    const QSet<QString> equipKeys = collectPkSet(store, "CFGEQUIP");
    const QSet<QString> ykKeys = collectPkSet(store, "RTCONTROL");
    const QSet<QString> ysKeys = collectPkSet(store, "ARPSET");
    const QSet<QString> groupKeys = collectPkSet(store, "SEQDEVSTATUSGROUP");
    const QSet<QString> statusKeys = collectPkSet(store, "SEQDEVSTATUS");
    const bool hasScriptTable = store->rowCount(QStringLiteral("RTSCRIPTEXPRESSINFO")) > 0;
    const QSet<QString> scriptKeys = collectPkSet(store, "RTSCRIPTEXPRESSINFO");

    // 1. 设备状态组与设备状态明细校验
    const QString grpTable = QStringLiteral("SEQDEVSTATUSGROUP");
    const QString stTable = QStringLiteral("SEQDEVSTATUS");
    QHash<QString, int> statesPerGroup;
    QHash<QString, QSet<QString> > stateNosPerGroup;
    for (int r = 0; r < store->rowCount(stTable); ++r) {
        const QString stId = store->primaryKeyOf(stTable, r);
        const QString grpId =
            normIntKey(store->cell(stTable, r, QStringLiteral("DEVSTATUSGROUPID")));
        const QString stNo =
            normIntKey(store->cell(stTable, r, QStringLiteral("DEVSTATUSINGROUPNO")));
        const qint64 formulaId = parseIntCell(store, stTable, r, "DEVSTATUSFORMULAID", 0);

        if (grpId.isEmpty() || !groupKeys.contains(grpId)) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("设备状态 %1 引用的状态组 %2 不存在").arg(stId, grpId),
                         QStringLiteral("seq.groups"), QStringLiteral("SEQDEVSTATUS:") + stId);
            continue;
        }
        statesPerGroup[grpId] = statesPerGroup.value(grpId, 0) + 1;
        const QString grpPage = QStringLiteral("seq.group:") + grpId;
        if (!stNo.isEmpty()) {
            if (stateNosPerGroup[grpId].contains(stNo)) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.DUP_NO",
                    StudioUi::tr("状态组 %1 内存在重复的状态组内序号 %2").arg(grpId, stNo),
                    grpPage, QStringLiteral("SEQDEVSTATUS:") + stId);
            } else {
                stateNosPerGroup[grpId].insert(stNo);
            }
        }
        if (formulaId > 0 && hasScriptTable && !scriptKeys.contains(QString::number(formulaId))) {
            pushSeqIssue(
                &issues, MessageLevel::Error, "SEQ.SCRIPT",
                StudioUi::tr("设备状态 %1 引用的判据公式 %2 不存在").arg(stId).arg(formulaId),
                grpPage, QStringLiteral("SEQDEVSTATUS:") + stId);
        }
    }

    QSet<QString> groupNames;
    for (int r = 0; r < store->rowCount(grpTable); ++r) {
        const QString grpId = normIntKey(store->primaryKeyOf(grpTable, r));
        const QString name =
            store->cell(grpTable, r, QStringLiteral("DEVSTATUSGROUPNAME")).trimmed();
        const QString grpPage = QStringLiteral("seq.group:") + grpId;
        const qint64 siteId = parseIntCell(store, grpTable, r, "SITEID", 0);
        const qint64 bayId = parseIntCell(store, grpTable, r, "BAYID", 0);
        const qint64 unitId = parseIntCell(store, grpTable, r, "LINKUNITID", 0);
        const qint64 ysId = parseIntCell(store, grpTable, r, "LINKYSID", 0);

        if (siteId > 0 && !siteKeys.contains(QString::number(siteId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("设备状态组「%1」关联的厂站 %2 不存在").arg(name).arg(siteId),
                         grpPage, QStringLiteral("SEQDEVSTATUSGROUP#SITEID"));
        }
        if (bayId > 0 && !bayKeys.contains(QString::number(bayId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("设备状态组「%1」关联的间隔 %2 不存在").arg(name).arg(bayId),
                         grpPage, QStringLiteral("SEQDEVSTATUSGROUP#BAYID"));
        }
        if (unitId > 0 && !unitKeys.contains(QString::number(unitId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("设备状态组「%1」关联的装置 %2 不存在").arg(name).arg(unitId),
                         grpPage, QStringLiteral("SEQDEVSTATUSGROUP#LINKUNITID"));
        }
        if (ysId > 0 && !ysKeys.contains(QString::number(ysId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("设备状态组「%1」关联的遥设 %2 不存在").arg(name).arg(ysId),
                         grpPage, QStringLiteral("SEQDEVSTATUSGROUP#LINKYSID"));
        }
        const QString scopeName =
            QStringLiteral("%1|%2|%3").arg(siteId).arg(bayId).arg(name);
        if (!name.isEmpty()) {
            if (groupNames.contains(scopeName)) {
                pushSeqIssue(&issues, MessageLevel::Error, "SEQ.DUP_NAME",
                             StudioUi::tr("同一间隔下存在重名的设备状态组「%1」").arg(name),
                             grpPage, QStringLiteral("SEQDEVSTATUSGROUP#DEVSTATUSGROUPNAME"));
            } else {
                groupNames.insert(scopeName);
            }
        }
        if (statesPerGroup.value(grpId, 0) == 0) {
            pushSeqIssue(&issues, MessageLevel::Warning, "SEQ.EMPTY",
                         StudioUi::tr("设备状态组「%1」尚未配置任何设备状态项").arg(name), grpPage,
                         QStringLiteral("SEQDEVSTATUSGROUP#DEVSTATUSGROUPNAME"));
        }
    }

    // 2. 顺控操作票与步骤票项校验
    const QString tTable = QStringLiteral("SEQCTRLTICKET");
    const QString iTable = QStringLiteral("SEQCTRLTICKETITEM");
    const QSet<QString> ticketKeys = collectPkSet(store, "SEQCTRLTICKET");
    QHash<QString, int> itemsPerTicket;
    QHash<QString, QSet<QString> > itemNosPerTicket;

    for (int r = 0; r < store->rowCount(iTable); ++r) {
        const QString itemId = store->primaryKeyOf(iTable, r);
        const QString tId =
            normIntKey(store->cell(iTable, r, QStringLiteral("SEQCTRLTICKETID")));
        const QString itemNo =
            normIntKey(store->cell(iTable, r, QStringLiteral("SEQCTRLTICKETITEMNO")));
        const QString desc =
            store->cell(iTable, r, QStringLiteral("SEQCTRLTICKETITEMDESC")).trimmed();

        if (tId.isEmpty() || !ticketKeys.contains(tId)) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("顺控票项 %1 所属的操作票 %2 不存在").arg(itemId, tId),
                         QStringLiteral("seq.tickets"),
                         QStringLiteral("SEQCTRLTICKETITEM:") + itemId);
            continue;
        }
        itemsPerTicket[tId] = itemsPerTicket.value(tId, 0) + 1;
        const QString tPage = QStringLiteral("seq.ticket:") + tId;
        const QString itemObj = QStringLiteral("SEQCTRLTICKETITEM:") + itemId;

        if (!itemNo.isEmpty()) {
            if (itemNosPerTicket[tId].contains(itemNo)) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.DUP_NO",
                    StudioUi::tr("操作票 %1 存在重复的步骤序号 %2").arg(tId, itemNo), tPage,
                    itemObj);
            } else {
                itemNosPerTicket[tId].insert(itemNo);
            }
        }

        const qint64 execCond = parseIntCell(store, iTable, r, "EXECUTECONDITIONID", 0);
        const qint64 confCond = parseIntCell(store, iTable, r, "CONFIRMCONDITIONID", 0);
        if (execCond > 0 && hasScriptTable && !scriptKeys.contains(QString::number(execCond))) {
            pushSeqIssue(
                &issues, MessageLevel::Error, "SEQ.SCRIPT",
                StudioUi::tr("操作票 %1 第 %2 步引用的执行条件公式 %3 不存在")
                    .arg(tId, itemNo)
                    .arg(execCond),
                tPage, itemObj);
        }
        if (confCond > 0 && hasScriptTable && !scriptKeys.contains(QString::number(confCond))) {
            pushSeqIssue(
                &issues, MessageLevel::Error, "SEQ.SCRIPT",
                StudioUi::tr("操作票 %1 第 %2 步引用的确认条件公式 %3 不存在")
                    .arg(tId, itemNo)
                    .arg(confCond),
                tPage, itemObj);
        }

        const QString rawType = store->cell(iTable, r, QStringLiteral("ADDITIONALTYPE")).trimmed();
        const qint64 actionType = rawType.isEmpty() ? 0 : parseIntCell(store, iTable, r, "ADDITIONALTYPE", -1);
        const qint64 devId = parseIntCell(store, iTable, r, "DEVICEID", 0);
        const QString devKey = QString::number(devId);
        if (actionType < 0 || actionType > 5) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.ACTION_TYPE",
                         StudioUi::tr("操作票 %1 第 %2 步动作类型 ADDITIONALTYPE=%3 无效（应为 0..5）")
                             .arg(tId, itemNo, rawType),
                         tPage, itemObj);
        } else if (actionType == 0) {
            if (devId <= 0 || (!ykKeys.contains(devKey) && !equipKeys.contains(devKey))) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.TARGET",
                    StudioUi::tr("操作票 %1 第 %2 步「%3」关联的遥控/设备（ID=%4）不存在")
                        .arg(tId, itemNo, desc)
                        .arg(devId),
                    tPage, itemObj);
            }
        } else if (actionType == 3) {
            if (devId <= 0 || (!ysKeys.contains(devKey) && !ykKeys.contains(devKey))) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.TARGET",
                    StudioUi::tr("操作票 %1 第 %2 步「%3」关联的遥设/控制点（ID=%4）不存在")
                        .arg(tId, itemNo, desc)
                        .arg(devId),
                    tPage, itemObj);
            }
        } else if (actionType == 4) {
            const int sg = parseSettingGroupFromItem(
                store->cell(iTable, r, QStringLiteral("ADDITIONALINFO")),
                parseIntCell(store, iTable, r, "OPERTYPE", 0));
            if (sg <= 0 || sg > 255) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.SG",
                    StudioUi::tr("操作票 %1 第 %2 步定值区切换目标区号无效（应为 1..255）")
                        .arg(tId, itemNo),
                    tPage, itemObj);
            }
            if (devId <= 0 || (!ysKeys.contains(devKey) && !ykKeys.contains(devKey))) {
                pushSeqIssue(
                    &issues, MessageLevel::Error, "SEQ.TARGET",
                    StudioUi::tr("操作票 %1 第 %2 步定值区切换目标点（ID=%3）不存在")
                        .arg(tId, itemNo)
                        .arg(devId),
                    tPage, itemObj);
            }
        }
    }

    QSet<QString> ticketNames;
    for (int r = 0; r < store->rowCount(tTable); ++r) {
        const QString tId = normIntKey(store->primaryKeyOf(tTable, r));
        const QString name = store->cell(tTable, r, QStringLiteral("SEQCTRLTICKETNAME")).trimmed();
        const QString tPage = QStringLiteral("seq.ticket:") + tId;
        const qint64 siteId = parseIntCell(store, tTable, r, "SITEID", 0);
        const qint64 bayId = parseIntCell(store, tTable, r, "BAYID", 0);
        const qint64 grpId = parseIntCell(store, tTable, r, "DEVSTATUSGROUPID", 0);
        const qint64 srcState = parseIntCell(store, tTable, r, "SOURCEDEVSTATEID", 0);
        const qint64 dstState = parseIntCell(store, tTable, r, "TARGETDEVSTATEID", 0);
        const qint64 linkYk = parseIntCell(store, tTable, r, "LINKSEQYKID", 0);
        const qint64 errExp = parseIntCell(store, tTable, r, "ERROREXPID", 0);

        if (siteId > 0 && !siteKeys.contains(QString::number(siteId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的厂站 %2 不存在").arg(name).arg(siteId),
                         tPage, QStringLiteral("SEQCTRLTICKET#SITEID"));
        }
        if (bayId > 0 && !bayKeys.contains(QString::number(bayId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的间隔 %2 不存在").arg(name).arg(bayId),
                         tPage, QStringLiteral("SEQCTRLTICKET#BAYID"));
        }
        if (grpId > 0 && !groupKeys.contains(QString::number(grpId))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的设备状态组 %2 不存在").arg(name).arg(grpId),
                         tPage, QStringLiteral("SEQCTRLTICKET#DEVSTATUSGROUPID"));
        }
        if (srcState > 0 && !statusKeys.contains(QString::number(srcState))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的源设备状态 %2 不存在").arg(name).arg(srcState),
                         tPage, QStringLiteral("SEQCTRLTICKET#SOURCEDEVSTATEID"));
        }
        if (dstState > 0 && !statusKeys.contains(QString::number(dstState))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的目标设备状态 %2 不存在")
                             .arg(name)
                             .arg(dstState),
                         tPage, QStringLiteral("SEQCTRLTICKET#TARGETDEVSTATEID"));
        }
        if (linkYk > 0 && !ykKeys.contains(QString::number(linkYk))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.FK",
                         StudioUi::tr("操作票「%1」关联的触发遥控点 %2 不存在").arg(name).arg(linkYk),
                         tPage, QStringLiteral("SEQCTRLTICKET#LINKSEQYKID"));
        }
        if (errExp > 0 && hasScriptTable && !scriptKeys.contains(QString::number(errExp))) {
            pushSeqIssue(&issues, MessageLevel::Error, "SEQ.SCRIPT",
                         StudioUi::tr("操作票「%1」引用的异常表达式 %2 不存在").arg(name).arg(errExp),
                         tPage, QStringLiteral("SEQCTRLTICKET#ERROREXPID"));
        }
        const QString scopeName =
            QStringLiteral("%1|%2|%3").arg(siteId).arg(bayId).arg(name);
        if (!name.isEmpty()) {
            if (ticketNames.contains(scopeName)) {
                pushSeqIssue(&issues, MessageLevel::Error, "SEQ.DUP_NAME",
                             StudioUi::tr("同一间隔下存在重名的顺控操作票「%1」").arg(name), tPage,
                             QStringLiteral("SEQCTRLTICKET#SEQCTRLTICKETNAME"));
            } else {
                ticketNames.insert(scopeName);
            }
        }
        if (itemsPerTicket.value(tId, 0) == 0) {
            pushSeqIssue(&issues, MessageLevel::Warning, "SEQ.EMPTY",
                         StudioUi::tr("操作票「%1」尚未配置任何步骤票项").arg(name), tPage,
                         QStringLiteral("SEQCTRLTICKET#SEQCTRLTICKETNAME"));
        }
    }
    return issues;
}

QVector<ParamChoice> seqActionTypeChoices() {
    QVector<ParamChoice> choices;
    choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("遥控操作")});
    choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("条件检查")});
    choices.append(ParamChoice{QStringLiteral("2"), StudioUi::tr("延时等待")});
    choices.append(ParamChoice{QStringLiteral("3"), StudioUi::tr("遥设下发")});
    choices.append(ParamChoice{QStringLiteral("4"), StudioUi::tr("定值区切换")});
    choices.append(ParamChoice{QStringLiteral("5"), StudioUi::tr("人工确认")});
    return choices;
}

QVector<ParamChoice> seqErrorDealChoices() {
    QVector<ParamChoice> choices;
    choices.append(ParamChoice{QStringLiteral("0"), StudioUi::tr("中止整票")});
    choices.append(ParamChoice{QStringLiteral("1"), StudioUi::tr("非安全项跳过继续")});
    choices.append(ParamChoice{QStringLiteral("2"), StudioUi::tr("暂停等待人工确认")});
    return choices;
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
    if (tickets) {
        grid.choices.insert(QStringLiteral("DEALERRORTYPE"), seqErrorDealChoices);
    }
    page->addGrid(grid);
    page->setExtraCheck([tickets](const RecordPage *p, StudioContext *ctx) {
        QVector<ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QString prefix =
            tickets ? QStringLiteral("seq.ticket:") : QStringLiteral("seq.group:");
        const QVector<ValidationIssue> all = validateSequenceConfig(&snapshot);
        for (int i = 0; i < all.size(); ++i) {
            const ValidationIssue &it = all.at(i);
            if (it.pageKey == p->pageKey() || it.pageKey.startsWith(prefix)) {
                out.append(it);
            }
        }
        return out;
    });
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
    for (int i = 0; i < form.params.size(); ++i) {
        if (form.params.at(i).column == QLatin1String("DEALERRORTYPE")) {
            form.params[i].kind = ParamKind::Choice;
            form.params[i].choices = seqErrorDealChoices();
        }
    }
    page->addForm(form);
    RecordGridSpec items;
    items.table = QStringLiteral("SEQCTRLTICKETITEM");
    items.title = StudioUi::tr("票项");
    items.filterColumn = QStringLiteral("SEQCTRLTICKETID");
    items.filterValue = id;
    items.choices.insert(QStringLiteral("ADDITIONALTYPE"), seqActionTypeChoices);
    items.choices.insert(QStringLiteral("DEALERRORTYPE"), seqErrorDealChoices);
    page->addGrid(items);
    page->setExtraCheck([](const RecordPage *p, StudioContext *ctx) {
        QVector<ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QVector<ValidationIssue> all = validateSequenceConfig(&snapshot);
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).pageKey == p->pageKey()) {
                out.append(all.at(i));
            }
        }
        return out;
    });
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
    page->setExtraCheck([](const RecordPage *p, StudioContext *ctx) {
        QVector<ValidationIssue> out;
        if (ctx == nullptr || ctx->store() == nullptr) {
            return out;
        }
        StudioStore snapshot;
        ctx->store()->buildCheckSnapshot(p->checkBuffers(), &snapshot);
        const QVector<ValidationIssue> all = validateSequenceConfig(&snapshot);
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).pageKey == p->pageKey()) {
                out.append(all.at(i));
            }
        }
        return out;
    });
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
    registry->addFullCheck(SectionOrder::kSequence, [](StudioContext *context) {
        if (context == nullptr || context->checkStore() == nullptr) {
            return;
        }
        reportValidationIssues(context, moduleName(),
                               validateSequenceConfig(context->checkStore()),
                               StudioUi::tr("程序化操作配置校验通过，未发现问题"));
    });
}

}  // namespace studio
}  // namespace arp
