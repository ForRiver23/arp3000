#include "studio_check_harness.h"

#include "arp/studio/config_page.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_form.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "database_pages.h"
#include "overview_model.h"
#include "overview_page.h"
#include "record_model.h"
#include "synthetic_fixture.h"

#include <QAbstractItemDelegate>
#include <QAbstractItemModel>
#include <QAction>
#include <QComboBox>
#include <QHeaderView>
#include <QItemSelection>
#include <QLineEdit>
#include <QMetaProperty>
#include <QStyleOptionViewItem>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QTreeWidget>
#include <QUndoStack>

#include <memory>

namespace arp {
namespace studio {
namespace check_detail {

namespace {

QString unitCell(const StudioStore *store, const QString &unitId, const char *column) {
    const int row =
        firstRowWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unitId);
    return row < 0 ? QString()
                   : store->cell(QStringLiteral("RTUNITINFO"), row, QLatin1String(column));
}

/* 像用户那样在 index 上改值提交：委托建编辑器、填值、写回（Ctrl/Shift 多选了同一列时一起改）。 */
void commitCell(QAbstractItemView *view, const QModelIndex &index, const QString &value) {
    QAbstractItemDelegate *delegate = view->itemDelegate(index);
    std::unique_ptr<QWidget> editor(
        delegate->createEditor(view->viewport(), QStyleOptionViewItem(), index));
    delegate->setEditorData(editor.get(), index);
    QComboBox *box = qobject_cast<QComboBox *>(editor.get());
    if (box != nullptr) {
        box->setCurrentIndex(box->findData(value));
    } else {
        editor->metaObject()->userProperty().write(editor.get(), value);
    }
    delegate->setModelData(editor.get(), view->model(), index);
}

/* Ctrl/Shift 多选：选中 column 列的 rows 这几格，当前格是第一格。 */
void selectCells(QAbstractItemView *view, int column, const QList<int> &rows) {
    QAbstractItemModel *model = view->model();
    QItemSelection selection;
    for (int i = 0; i < rows.size(); ++i) {
        selection.select(model->index(rows.at(i), column), model->index(rows.at(i), column));
    }
    view->selectionModel()->setCurrentIndex(model->index(rows.first(), column),
                                            QItemSelectionModel::NoUpdate);
    view->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
}

QStringList columnTexts(QAbstractItemView *view, int column, const QList<int> &rows) {
    QStringList texts;
    for (int i = 0; i < rows.size(); ++i) {
        texts.append(view->model()->index(rows.at(i), column).data(Qt::EditRole).toString());
    }
    return texts;
}


/* 总览页里一列的序号（按表头的原列名）。 */
int overviewSection(QTableView *view, const QString &column) {
    return headerNames(view->model(), Qt::ToolTipRole).indexOf(column);
}

/* 装置页的参数精简与下拉：只保留 21 项核心参数，隐藏底层端口索引/C网/原始规约串/CRC标志；
 * 双网是「单网 / 双网」下拉，规约与录波调取方式是下拉，A/B 网通道状态、使用遥信是本装置遥信下拉。 */
void checkUnitDoubleNetParams(RecordPage *unit) {
    QAbstractItemModel *model = nullptr;
    const QList<QTableView *> views =
        unit == nullptr ? QList<QTableView *>() : unit->findChildren<QTableView *>();
    for (int i = 0; i < views.size() && model == nullptr; ++i) {
        QAbstractItemModel *candidate = views.at(i)->model();
        for (int r = 0; candidate != nullptr && r < candidate->rowCount(); ++r) {
            if (candidate->index(r, 0).data(Qt::ToolTipRole).toString() == QLatin1String("DOUBLENET")) {
                model = candidate;
                break;
            }
        }
    }
    expect(model != nullptr, QStringLiteral("装置参数表单里有双网一项"));
    if (model == nullptr) {
        return;
    }
    expect(model->rowCount() == 21,
           QStringLiteral("装置参数页精简为 21 项核心参数（实际 %1 项）").arg(model->rowCount()));
    QStringList columns;
    QStringList found;
    bool hasProtocolChoice = false;
    bool hasWaveWayChoice = false;
    for (int r = 0; r < model->rowCount(); ++r) {
        const QString column = model->index(r, 0).data(Qt::ToolTipRole).toString();
        const QString rule = model->index(r, 1).data(Qt::ToolTipRole).toString();
        columns << column;
        if (column == QLatin1String("DOUBLENET") && rule.contains(QStringLiteral("单网 / 双网"))) {
            found << column;
        }
        if ((column == QLatin1String("AYXID") || column == QLatin1String("BYXID") ||
             column == QLatin1String("ACHANNELUSINGYXID") ||
             column == QLatin1String("BCHANNELUSINGYXID")) &&
            rule.contains(QStringLiteral("遥信点"))) {
            found << column;
        }
        if (column == QLatin1String("PROTOCOL") && rule.contains(QStringLiteral("未配置"))) {
            hasProtocolChoice = true;
        }
        if (column == QLatin1String("GETWAVEWAY") &&
            rule.contains(QStringLiteral("按照时间段调取"))) {
            hasWaveWayChoice = true;
        }
    }
    expect(!columns.contains(QStringLiteral("SECTID")) &&
               !columns.contains(QStringLiteral("MAINPORTINSECTID")) &&
               !columns.contains(QStringLiteral("SLAVEPORTINSECTID")) &&
               !columns.contains(QStringLiteral("UNITINNODESEQID")) &&
               !columns.contains(QStringLiteral("RESINFO")) &&
               !columns.contains(QStringLiteral("IPC")) &&
               !columns.contains(QStringLiteral("CRCLCK")),
           QStringLiteral("装置参数页不再堆砌底层挂载索引、规约原串、C网与CRC内部列"));
    expect(hasProtocolChoice && hasWaveWayChoice,
           QStringLiteral("装置参数页通讯规约与录波文件调取方式均为下拉选择"));
    expect(found.size() == 5,
           QStringLiteral("装置页双网是单网/双网下拉、A/B 网通道遥信是遥信下拉：%1")
               .arg(found.join(QLatin1Char(' '))));
}


}  // namespace

void checkNetworkConfig(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    expect(nav != nullptr && nav->tree()->topLevelItemCount() == 3,
           QStringLiteral("数据库组态导航有三支根节点"));
    if (nav == nullptr || nav->tree()->topLevelItemCount() < 3) {
        return;
    }
    QTreeWidgetItem *system = nav->tree()->topLevelItem(1);
    expect(system != nullptr && system->childCount() == 2,
           QStringLiteral("「系统组态」下只有「系统参数」和「网络配置」两支"));
    if (system != nullptr && system->childCount() == 2) {
        QTreeWidgetItem *params = system->child(0);
        QTreeWidgetItem *network = system->child(1);
        expect(NavigatorTree::pageKeyOf(params) == QLatin1String("db.sys:system") &&
                   params->childCount() == 4,
               QStringLiteral("「系统参数」节点可打开且下挂四项运行参数"));
        QStringList sysTitles;
        for (int i = 0; i < params->childCount(); ++i) {
            sysTitles.append(params->child(i)->text(0));
        }
        expect(sysTitles == words("后台服务器运行参数 后台客户端运行参数 保护工程师站运行参数 五防系统参数"),
               QStringLiteral("系统参数四项顺序正确：") + sysTitles.join(QLatin1Char(' ')));
        expect(NavigatorTree::pageKeyOf(network) == QLatin1String("db.network") &&
                   network->childCount() == app->store()->rowCount(QStringLiteral("RTNODEINFO")) &&
                   (network->childCount() == 0 ||
                    (NavigatorTree::pageKeyOf(network->child(0)) == QLatin1String("db.network") &&
                     NavigatorTree::objectKeyOf(network->child(0)).startsWith(
                         QLatin1String("RTNODEINFO:")))),
               QStringLiteral("「网络配置」照 NS3000 列出各台设备，双击打开总览并选中它（不各建页）"));
    }

    RecordPage *wf = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.sys:wf")));
    expect(wf != nullptr && wf->tabs()->count() == 3,
           QStringLiteral("五防系统参数页合并了五防系统参数、五防通讯配置与五防运行参数三页签"));

    ConfigPage *netPage = window->openPage(QStringLiteral("db.network"));
    expect(netPage != nullptr && netPage->pageTitle() == QStringLiteral("网络配置"),
           QStringLiteral("打开网络配置总览页"));
    if (netPage == nullptr) {
        return;
    }
    expect(netPage->pageToolBars().size() == 1, QStringLiteral("网络配置页有工具条"));
    checkIconBar(netPage->pageToolBars().value(0), QStringLiteral("网络配置工具条"));
    QTableView *view = netPage->findChild<QTableView *>(QStringLiteral("grid.RTNODEINFO"));
    expect(view != nullptr && view->model() != nullptr, QStringLiteral("网络配置页有设备表"));
    if (view == nullptr || view->model() == nullptr) {
        return;
    }
    const QStringList headers = headerNames(view->model(), Qt::DisplayRole);
    expect(headers == words("名称 节点ID 别名 逻辑ID 厂站 类型 A网IP B网IP C网IP A网状态 B网状态 C网状态"),
           QStringLiteral("网络配置 12 列标题正确：") + headers.join(QLatin1Char(' ')));
    expect(headerNames(view->model(), Qt::ToolTipRole) == networkListColumns(),
           QStringLiteral("网络配置 12 列映射列正确"));
    expect(view->verticalHeader()->isVisible() && !view->horizontalHeader()->stretchLastSection(),
           QStringLiteral("网络配置表显示行号且列宽按内容展开"));
    expect(view->model()->rowCount() >= 2 &&
               view->model()->index(0, 4).data(Qt::DisplayRole).toString() == QStringLiteral("测试站") &&
               view->model()->index(0, 5).data(Qt::DisplayRole).toString() == QStringLiteral("服务器") &&
               view->model()->index(0, 9).data(Qt::DisplayRole).toString() == QStringLiteral("未配置"),
           QStringLiteral("网络配置表翻译厂站名、类型与未配置状态"));

    /* 厂站配置下：先「间隔配置」（工程上先建间隔、再在间隔里定义装置和
     * IO），后「二次设备配置」总览；
     * 间隔下不再重复挂载二次装置，装置清单在间隔页的「二次设备」页签。 */
    QTreeWidgetItem *sites = nav->tree()->topLevelItem(2);
    expect(sites != nullptr && sites->childCount() >= 1, QStringLiteral("「厂站配置」下有厂站"));
    if (sites != nullptr && sites->childCount() >= 1) {
        QTreeWidgetItem *site = sites->child(0);
        expect(site->childCount() == 2 && site->child(0)->text(0) == QStringLiteral("二次设备配置") &&
                   site->child(1)->text(0) == QStringLiteral("间隔配置"),
               QStringLiteral("厂站下照 NS3000 先「二次设备配置」、后「间隔配置」两支"));
        if (site->childCount() == 2) {
            QTreeWidgetItem *unitsBranch = site->child(0);
            QTreeWidgetItem *baysBranch = site->child(1);
            expect(NavigatorTree::pageKeyOf(unitsBranch) == QLatin1String("db.units:1") &&
                       unitsBranch->childCount() == app->store()->rowCount(QStringLiteral("RTUNITINFO")),
                   QStringLiteral("「二次设备配置」节点打开总览页并列出本站全部装置"));
            int siteBays = 0;
            for (int r = 0; r < app->store()->rowCount(QStringLiteral("CFGBAY")); ++r) {
                siteBays += sameKey(app->store()->cell(QStringLiteral("CFGBAY"), r,
                                                       QStringLiteral("SITEID")),
                                    QStringLiteral("1"))
                                ? 1
                                : 0;
            }
            expect(baysBranch->childCount() == siteBays && siteBays > 0 &&
                       baysBranch->child(0)->childCount() == 0,
                   QStringLiteral("「间隔配置」下只列间隔名称，不列一次设备和装置"));
        }
    }

    RecordPage *unitTabs =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    expect(unitTabs != nullptr &&
               tabTexts(unitTabs->tabs()) == words("装置参数 遥测 遥信 遥控 遥脉 遥设 一次设备"),
           QStringLiteral("装置页配齐装置参数、五遥点表与一次设备（间隔只建间隔）"));
    QToolBar *unitBar = unitTabs != nullptr ? unitTabs->pageToolBars().value(0) : nullptr;
    expect(unitBar != nullptr &&
               unitBar->findChild<QAction *>(QStringLiteral("action.unit.modbusRules")) == nullptr,
           QStringLiteral("数据库组态装置页不混入规约解析配置按钮"));
    checkUnitDoubleNetParams(unitTabs);

    ConfigPage *unitsPage = window->openPage(QStringLiteral("db.units:1"));
    expect(unitsPage != nullptr && unitsPage->pageTitle() == QStringLiteral("二次设备配置"),
           QStringLiteral("打开二次设备配置总览页"));
    if (unitsPage != nullptr) {
        expect(unitsPage->pageToolBars().size() == 1, QStringLiteral("二次设备总览页有工具条"));
        QToolBar *unitsBar = unitsPage->pageToolBars().value(0);
        checkIconBar(unitsBar, QStringLiteral("二次设备工具条"));
        QStringList unitsActions;
        for (int i = 0; unitsBar != nullptr && i < unitsBar->actions().size(); ++i) {
            if (!unitsBar->actions().at(i)->isSeparator()) {
                unitsActions << unitsBar->actions().at(i)->text();
            }
        }
        expect(unitsActions.contains(QStringLiteral("五遥信号导入…")) &&
                   unitsActions.contains(QStringLiteral("添加一次设备…")),
               QStringLiteral("二次设备配置工具条提供五遥信号导入与添加一次设备：") +
                   unitsActions.join(QLatin1Char(' ')));
        QTableView *unitsView = unitsPage->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"));
        expect(unitsView != nullptr && unitsView->model() != nullptr, QStringLiteral("二次设备总览页有装置表"));
        if (unitsView != nullptr && unitsView->model() != nullptr) {
            const QStringList unitHeaders = headerNames(unitsView->model(), Qt::DisplayRole);
            expect(unitHeaders == words("单元名称 单元ID 所属间隔 单元模板 IEDName 逻辑节点 "
                                        "通讯规约 通讯地址 AB网互为备用 A网IP A网端口 B网IP B网端口"),
                   QStringLiteral("二次设备总览表 13 列核心标题正确：") +
                       unitHeaders.join(QLatin1Char(' ')));
            expect(headerNames(unitsView->model(), Qt::ToolTipRole) == unitListColumns(),
                   QStringLiteral("二次设备总览表 13 列映射列正确"));
            expect(unitsView->verticalHeader()->isVisible() &&
                       !unitsView->horizontalHeader()->stretchLastSection(),
                   QStringLiteral("二次设备总览表显示行号且列宽按内容展开"));
            expect(unitsView->model()->rowCount() ==
                           app->store()->rowCount(QStringLiteral("RTUNITINFO")) &&
                       unitsView->model()->index(0, 2).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("110kV 出线") &&
                       unitsView->model()->index(0, 3).data(Qt::DisplayRole).toString() ==
                           syntheticModelName() &&
                       unitsView->model()->index(0, 5).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("示例前置") &&
                       unitsView->model()->index(0, 6).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("IEC 103") &&
                       unitsView->model()->index(0, 8).data(Qt::DisplayRole).toString() ==
                           QStringLiteral("否"),
                   QStringLiteral("二次设备总览表翻译所属间隔、单元模板、逻辑节点、通讯规约与双网"));
            emit unitsView->doubleClicked(unitsView->model()->index(0, 0));
            settle();
            expect(window->currentPage() != nullptr &&
                       window->currentPage()->pageKey() == QLatin1String("db.unit:1"),
                   QStringLiteral("双击二次设备总览表一行打开对应装置页"));
        }
    }
}


/* 「间隔配置」只有一个总览表：只列间隔自己的参数，名称、变比这些在表里就地改、Ctrl/Shift
 * 成批改，保存时一个事务写库；树上不列单个间隔（用户
 * 2026-11-25「全部的参数应该在间隔配置在总览界面改」）。 */
void checkBaysOverview(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    QTreeWidgetItem *sites = nav != nullptr ? nav->tree()->topLevelItem(2) : nullptr;
    QTreeWidgetItem *site = sites != nullptr ? sites->child(0) : nullptr;
    QTreeWidgetItem *branch = site != nullptr ? site->child(1) : nullptr;
    expect(branch != nullptr && branch->text(0) == QStringLiteral("间隔配置") &&
               NavigatorTree::pageKeyOf(branch) == QLatin1String("db.bays:1") &&
               branch->childCount() > 1,
           QStringLiteral("「间隔配置」节点打开本站间隔总览页，下面列间隔名称"));
    if (branch != nullptr && branch->childCount() > 1) {
        emit nav->tree()->itemActivated(branch->child(1), 0);
        settle();
        OverviewPage *opened = dynamic_cast<OverviewPage *>(window->currentPage());
        expect(opened != nullptr && opened->pageKey() == QLatin1String("db.bays:1") &&
                   QStringLiteral("CFGBAY:") +
                           opened->model()->keyAt(opened->view()->currentIndex().row()) ==
                       NavigatorTree::objectKeyOf(branch->child(1)),
               QStringLiteral("双击树上的间隔：打开间隔总览并选中这个间隔，不另建页"));
    }
    OverviewPage *page =
        dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.bays:1")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(page != nullptr && page->pageTitle() == QStringLiteral("间隔配置") &&
               page->pageToolBars().size() == 1 && view != nullptr &&
               view->objectName() == QLatin1String("grid.CFGBAY"),
           QStringLiteral("间隔配置总览页有标题、工具条和间隔表"));
    if (view == nullptr) {
        return;
    }
    QToolBar *bayBar = page->pageToolBars().value(0);
    checkIconBar(bayBar, QStringLiteral("间隔工具条"));
    QStringList bayActions;
    for (int i = 0; bayBar != nullptr && i < bayBar->actions().size(); ++i) {
        if (!bayBar->actions().at(i)->isSeparator()) {
            bayActions << bayBar->actions().at(i)->text();
        }
    }
    expect(bayActions == (QStringList() << QStringLiteral("新建间隔…") << QStringLiteral("删除间隔")),
           QStringLiteral("间隔工具条只保留间隔管理操作，不混入信号导入与一次设备：") +
               bayActions.join(QLatin1Char(' ')));
    const QStringList headers = headerNames(view->model(), Qt::DisplayRole);
    expect(headers == (QStringList()
                       << QStringLiteral("间隔名称") << QStringLiteral("间隔ID")
                       << QStringLiteral("PT 变比") << QStringLiteral("CT 变比")
                       << QStringLiteral("异常闪烁") << QStringLiteral("开关分闸告警报文")
                       << QStringLiteral("五防间隔闭锁状态遥信")),
           QStringLiteral("间隔总览只列间隔自己的参数：") + headers.join(QLatin1Char(' ')));
    StudioStore *store = app->store();
    const int bays =
        rowsWhere(store, QStringLiteral("CFGBAY"), QStringLiteral("SITEID"), QStringLiteral("1"));
    expect(view->model()->rowCount() == bays && bays >= 2 &&
               page->statusHint() == QStringLiteral("共 %1 个间隔").arg(bays),
           QStringLiteral("间隔总览列出本站全部间隔，状态栏写个数：") + page->statusHint());
    const int name = overviewSection(view, QStringLiteral("BAYNAME"));
    const int id = overviewSection(view, QStringLiteral("BAYID"));
    const int pt = overviewSection(view, QStringLiteral("PT"));
    const int lock = overviewSection(view, QStringLiteral("BAYWFLOCKYXID"));
    const QString bay0 = view->model()->index(0, id).data().toString();
    const QString bay1 = view->model()->index(1, id).data().toString();
    expect((view->model()->flags(view->model()->index(0, name)) & Qt::ItemIsEditable) &&
               (view->model()->flags(view->model()->index(0, pt)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, id)) & Qt::ItemIsEditable),
           QStringLiteral("间隔名称、变比在表里能改，间隔ID 只读"));
    bool ownBay = true;
    const QVector<ParamChoice> lockChoices = page->model()->choicesAt(0, lock);
    for (int i = 1; i < lockChoices.size(); ++i) {
        ownBay = ownBay && sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"),
                                             lockChoices.at(i).value, "BAYID"),
                                   bay0);
    }
    expect(lockChoices.size() > 1 && lockChoices.first().value == QLatin1String("-1") && ownBay,
           QStringLiteral("五防闭锁遥信每行只列本间隔的遥信，第一项是未配置"));
    const QString ptBefore0 = cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT");
    const QString ptBefore1 = cellByKey(store, QStringLiteral("CFGBAY"), bay1, "PT");
    selectCells(view, pt, QList<int>() << 0 << 1);
    commitCell(view, view->model()->index(0, pt), QStringLiteral("220"));
    expect(columnTexts(view, pt, QList<int>() << 0 << 1) == words("220 220") &&
               page->isModified() && page->undoStack()->count() == 1 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT") == ptBefore0,
           QStringLiteral("间隔总览 Ctrl/Shift 选两格改 PT：一起改、一步撤销，保存前库里不变"));
    const QString name0 = view->model()->index(0, name).data().toString();
    view->setCurrentIndex(view->model()->index(0, name));
    page->pasteText(QStringLiteral("\n"));
    selectCells(view, name, QList<int>() << 1);
    page->pasteText(name0 + QStringLiteral("\n"));
    QString error;
    expect(!page->save(&error) && error.contains(QStringLiteral("重名")),
           QStringLiteral("两个间隔改成同名时不保存，并说明：") + error);
    page->undoStack()->undo();
    expect(page->replaceAll(name0, name0 + QStringLiteral("甲")) == 1 &&
               view->model()->index(0, name).data().toString() == name0 + QStringLiteral("甲"),
           QStringLiteral("查找替换改名称列，一步撤销"));
    page->undoStack()->undo();
    expect(page->save(&error) && !page->isModified() &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "PT").toDouble() == 220.0 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay1, "PT").toDouble() == 220.0 &&
               cellByKey(store, QStringLiteral("CFGBAY"), bay0, "BAYNAME") == name0,
           QStringLiteral("保存间隔总览：两个间隔的 PT 写进库：") + error);
    selectCells(view, pt, QList<int>() << 0);
    commitCell(view, view->model()->index(0, pt), ptBefore0);
    selectCells(view, pt, QList<int>() << 1);
    commitCell(view, view->model()->index(1, pt), ptBefore1);
    expect(page->save(&error), QStringLiteral("变比改回原值：") + error);
    page->focusObject(QStringLiteral("CFGBAY:") + bay1);
    expect(view->currentIndex().row() == 1 && page->supportsEdit(EditAction::Delete) &&
               page->supportsEdit(EditAction::Copy),
           QStringLiteral("间隔总览定位到间隔后可以删除、复制"));
    window->closePages(QStringList() << QStringLiteral("db.bays:1"), QString());
    settle();
}

/* 厂站配置：点「厂站配置」打开厂站总览，名称、类型（电压等级）、供电局名称在表里改（用户
 * 2026-11-25）。 */
void checkSitesOverview(StudioApp *app, StudioWindow *window) {
    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.database"));
    QTreeWidgetItem *sites = nav != nullptr ? nav->tree()->topLevelItem(2) : nullptr;
    expect(sites != nullptr && NavigatorTree::pageKeyOf(sites) == QLatin1String("db.sites") &&
               sites->childCount() > 0 &&
               NavigatorTree::pageKeyOf(sites->child(0)) == QLatin1String("db.sites"),
           QStringLiteral("「厂站配置」和厂站节点都打开厂站总览"));
    OverviewPage *page = dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.sites")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(view != nullptr && headerNames(view->model(), Qt::DisplayRole) ==
                                  words("厂站名称 厂站ID 厂站类型 供电局名称"),
           QStringLiteral("厂站总览列厂站名称、厂站ID、厂站类型、供电局名称"));
    if (view == nullptr) {
        return;
    }
    const int type = overviewSection(view, QStringLiteral("SITETYPE"));
    const int gdj = overviewSection(view, QStringLiteral("GDJNAME"));
    const QVector<ParamChoice> siteChoices = page->model()->choicesAt(0, type);
    QStringList siteVoltNames;
    for (int i = 0; i < siteChoices.size(); ++i) {
        siteVoltNames.append(siteChoices.at(i).text);
    }
    expect(view->model()->index(0, type).data().toString() == QStringLiteral("110kV") &&
               siteChoices.size() == app->store()->rowCount(QStringLiteral("STDVOLTAGETYPE")) &&
               siteChoices.size() >= 21 && siteVoltNames.contains(QStringLiteral("1000kV")) &&
               siteVoltNames.contains(QStringLiteral("±800kV")) &&
               siteVoltNames.contains(QStringLiteral("750kV")) &&
               siteVoltNames.contains(QStringLiteral("500kV")) &&
               siteVoltNames.contains(QStringLiteral("330kV")) &&
               siteVoltNames.contains(QStringLiteral("220kV")) &&
               siteVoltNames.contains(QStringLiteral("66kV")) &&
               siteVoltNames.contains(QStringLiteral("20kV")) &&
               siteVoltNames.contains(QStringLiteral("6kV")) &&
               siteVoltNames.contains(QStringLiteral("0.69kV")) &&
               siteVoltNames.contains(QStringLiteral("0.22kV")) &&
               siteVoltNames.indexOf(QStringLiteral("1000kV")) <
                   siteVoltNames.indexOf(QStringLiteral("220kV")) &&
               siteVoltNames.indexOf(QStringLiteral("220kV")) <
                   siteVoltNames.indexOf(QStringLiteral("110kV")) &&
               siteVoltNames.indexOf(QStringLiteral("110kV")) <
                   siteVoltNames.indexOf(QStringLiteral("0.4kV")),
           QStringLiteral("厂站类型显示电压等级，下拉完整覆盖并按千伏降序排列"));
    const QString before =
        cellByKey(app->store(), QStringLiteral("CFGSITE"), QStringLiteral("1"), "GDJNAME");
    selectCells(view, gdj, QList<int>() << 0);
    commitCell(view, view->model()->index(0, gdj), QStringLiteral("自检供电局"));
    QString error;
    expect(page->save(&error) &&
               cellByKey(app->store(), QStringLiteral("CFGSITE"), QStringLiteral("1"), "GDJNAME") ==
                   QStringLiteral("自检供电局"),
           QStringLiteral("厂站总览改供电局名称，保存写库：") + error);
    selectCells(view, gdj, QList<int>() << 0);
    commitCell(view, view->model()->index(0, gdj), before);
    expect(page->save(&error), QStringLiteral("供电局名称改回原值：") + error);
    window->closePages(QStringList() << QStringLiteral("db.sites"), QString());
    settle();
}

/* 网络配置：名称、IP 在总览表里就地改，IP 不合法不保存；状态遥信、逻辑号在右键「修改…」的框里改。
 */
void checkNetworkOverviewEdit(StudioApp *app, StudioWindow *window) {
    OverviewPage *page =
        dynamic_cast<OverviewPage *>(window->openPage(QStringLiteral("db.network")));
    QTableView *view = page != nullptr ? page->view() : nullptr;
    expect(view != nullptr, QStringLiteral("网络配置是总览页"));
    if (view == nullptr) {
        return;
    }
    const int ip = overviewSection(view, QStringLiteral("NODEIP1"));
    const int card = overviewSection(view, QStringLiteral("CARD1YXID"));
    const int alias = overviewSection(view, QStringLiteral("NODEALIAID"));
    expect((view->model()->flags(view->model()->index(0, ip)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, card)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, alias)) & Qt::ItemIsEditable),
           QStringLiteral("网络配置表里 IP 能改，网卡状态遥信、逻辑ID 只读（在节点配置框里改）"));
    const QString node = page->model()->keyAt(0);
    const QString before = cellByKey(app->store(), QStringLiteral("RTNODEINFO"), node, "NODEIP1");
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), QStringLiteral("10.1.2"));
    QString error;
    expect(!page->save(&error) && !error.isEmpty(),
           QStringLiteral("网络配置表里填了不合法的 IP 不保存：") + error);
    page->undoStack()->undo();
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), QStringLiteral("10.1.2.3"));
    expect(page->save(&error) && cellByKey(app->store(), QStringLiteral("RTNODEINFO"), node,
                                           "NODEIP1") == QStringLiteral("10.1.2.3"),
           QStringLiteral("网络配置表里改 IP，保存写库：") + error);
    selectCells(view, ip, QList<int>() << 0);
    commitCell(view, view->model()->index(0, ip), before);
    expect(page->save(&error), QStringLiteral("IP 改回原值：") + error);
    window->closePages(QStringList() << QStringLiteral("db.network"), QString());
    settle();
}

/* 点表：Ctrl/Shift 选中同一列的几格后改一格，选中的这一列一起改、一步撤销；一个值粘贴到多格都填上。
 */
void checkGridBatchEdit(StudioWindow *window) {
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:1")));
    RecordGrid *grid = nullptr;
    for (int i = 0; page != nullptr && i < page->grids().size(); ++i) {
        if (page->grids().at(i)->buffer()->table() == QLatin1String("RTANALOG")) {
            grid = page->grids().at(i);
        }
    }
    expect(grid != nullptr && grid->view()->model()->rowCount() >= 4,
           QStringLiteral("装置页有至少 4 个遥测，用来试成批改"));
    if (grid == nullptr || grid->view()->model()->rowCount() < 4) {
        return;
    }
    QTableView *view = grid->view();
    const int column = grid->model()->sectionOf(QStringLiteral("STOREPERIOD"));
    const QList<int> rows = QList<int>() << 0 << 1 << 2;
    const QStringList before = columnTexts(view, column, rows);
    const QString fourth = view->model()->index(3, column).data(Qt::EditRole).toString();
    const int steps = page->undoStack()->count();
    selectCells(view, column, rows);
    commitCell(view, view->model()->index(0, column), QStringLiteral("17"));
    expect(columnTexts(view, column, rows) == words("17 17 17") &&
               view->model()->index(3, column).data(Qt::EditRole).toString() == fourth &&
               page->undoStack()->count() == steps + 1,
           QStringLiteral("点表多选同一列改一格：选中的三格一起改、没选的不动、算一步撤销"));
    page->undoStack()->undo();
    expect(columnTexts(view, column, rows) == before, QStringLiteral("撤销一步，三格都回到原值"));
    selectCells(view, column, rows);
    grid->pasteText(QStringLiteral("29\n"));
    expect(columnTexts(view, column, rows) == words("29 29 29") &&
               page->undoStack()->count() == steps + 1,
           QStringLiteral("一个值粘贴到选中的多格：都填上，算一步撤销"));
    page->undoStack()->undo();
    selectCells(view, column, QList<int>() << 1);
    commitCell(view, view->model()->index(1, column), QStringLiteral("31"));
    expect(view->model()->index(1, column).data(Qt::EditRole).toString() == QStringLiteral("31") &&
               view->model()->index(0, column).data(Qt::EditRole).toString() == before.at(0),
           QStringLiteral("只选一格时只改这一格"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.unit:1"), QString());
    settle();
}

/* 二次设备配置总览：Ctrl/Shift
 * 多选，通讯参数几列就地成批改，所属间隔这类连带别的表的列不能在这里改；
 * 改动进撤销栈、页标成已修改，保存时一个事务写库（用户 2026-11-25）。 */
void checkUnitListBatchEdit(StudioApp *app, StudioWindow *window) {
    ConfigPage *page = window->openPage(QStringLiteral("db.units:1"));
    QTableView *view = page != nullptr
                           ? page->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"))
                           : nullptr;
    expect(view != nullptr && view->model()->rowCount() >= 3 &&
               view->selectionMode() == QAbstractItemView::ExtendedSelection,
           QStringLiteral("二次设备配置总览可以 Ctrl/Shift 多选"));
    if (view == nullptr || view->model()->rowCount() < 3) {
        return;
    }
    const QStringList columns = unitListColumns();
    const int port = columns.indexOf(QStringLiteral("PORTA"));
    const int bay = columns.indexOf(QStringLiteral("BAYID"));
    const int net = columns.indexOf(QStringLiteral("DOUBLENET"));
    expect((view->model()->flags(view->model()->index(0, port)) & Qt::ItemIsEditable) &&
               !(view->model()->flags(view->model()->index(0, bay)) & Qt::ItemIsEditable),
           QStringLiteral("总览里通讯参数能改，所属间隔不能改（在装置页里改，点要跟着移）"));
    const QList<int> rows = QList<int>() << 0 << 1 << 2;
    QStringList ids;
    for (int i = 0; i < rows.size(); ++i) {
        ids.append(view->model()
                       ->index(rows.at(i), columns.indexOf(QStringLiteral("UNITID")))
                       .data(Qt::EditRole)
                       .toString());
    }
    const QStringList before = columnTexts(view, port, rows);
    selectCells(view, port, rows);
    commitCell(view, view->model()->index(0, port), QStringLiteral("2404"));
    selectCells(view, net, rows);
    commitCell(view, view->model()->index(0, net), QStringLiteral("1"));
    expect(
        columnTexts(view, port, rows) == words("2404 2404 2404") &&
            columnTexts(view, net, rows) == words("1 1 1") && page->isModified() &&
            page->undoStack()->count() == 2,
        QStringLiteral("总览多选改 A 网端口、AB 网互为备用：选中的行一起改，两步撤销，页已修改"));
    const StudioStore *store = app->store();
    expect(unitCell(store, ids.at(0), "PORTA") == before.at(0), QStringLiteral("没保存前库里不变"));
    QString error;
    expect(page->save(&error) && !page->isModified() && page->undoStack()->count() == 0,
           QStringLiteral("保存总览的修改：") + error);
    bool written = true;
    for (int i = 0; i < ids.size(); ++i) {
        written = written && unitCell(store, ids.at(i), "PORTA") == QLatin1String("2404") &&
                  unitCell(store, ids.at(i), "DOUBLENET") == QLatin1String("1");
    }
    expect(written, QStringLiteral("保存后三台装置的 A 网端口、AB 网互为备用都写进库"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.units:1"), QString());
    settle();
}

/*
 * 二次设备与间隔：间隔页有本间隔的装置清单；总览能按名称、间隔筛选、按列排序；装置页的厂站、模板只读、
 * 所属间隔只列本厂站的；换间隔保存时名下的点一起移过去，新加的点按装置现在的间隔带缺省值；
 * 装置在别处删掉后，打开的装置页标为已删除、不能保存，也不会写出挂在已删除装置上的点。
 */
void checkUnitAndBayRules(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    QString error;
    expect(app->login(QStringLiteral("维护"), QString(), &error),
           QStringLiteral("维护登录：") + error);
    const QString site = store->cell(QStringLiteral("CFGSITE"), 0, QStringLiteral("SITEID"));
    QHash<QString, QString> values;
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("自检间隔甲"));
    values.insert(QStringLiteral("SITEID"), site);
    const QString bayA = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("自检间隔乙"));
    const QString bayB = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.clear();
    values.insert(QStringLiteral("SITENAME"), QStringLiteral("自检别的厂站"));
    const QString otherSite = insertCopy(store, QStringLiteral("CFGSITE"), -1, values);
    values.clear();
    values.insert(QStringLiteral("BAYNAME"), QStringLiteral("别的厂站的间隔"));
    values.insert(QStringLiteral("SITEID"), otherSite);
    const QString otherBay = insertCopy(store, QStringLiteral("CFGBAY"), -1, values);
    values.clear();
    values.insert(QStringLiteral("UNITNAME"), QStringLiteral("自检装置"));
    values.insert(QStringLiteral("SITEID"), site);
    values.insert(QStringLiteral("BAYID"), bayA);
    const QString unit = insertCopy(store, QStringLiteral("RTUNITINFO"),
                                    firstRowWhere(store, QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), QStringLiteral("1")),
                                    values);
    values.clear();
    values.insert(QStringLiteral("UNITID"), unit);
    values.insert(QStringLiteral("SITEID"), site);
    values.insert(QStringLiteral("BAYID"), bayA);
    values.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("自检装置遥测"));
    const int analogTemplate = firstRowWhere(store, QStringLiteral("RTANALOG"),
                                             QStringLiteral("UNITID"), QStringLiteral("1"));
    const QString point = insertCopy(store, QStringLiteral("RTANALOG"), analogTemplate, values);

    ConfigPage *unitsPage = window->openPage(QStringLiteral("db.units:") + site);
    QLineEdit *search =
        unitsPage != nullptr
            ? unitsPage->findChild<QLineEdit *>(QStringLiteral("grid.RTUNITINFO.search"))
            : nullptr;
    QComboBox *bayFilter =
        unitsPage != nullptr
            ? unitsPage->findChild<QComboBox *>(QStringLiteral("grid.RTUNITINFO.bay"))
            : nullptr;
    QTableView *unitsView =
        unitsPage != nullptr ? unitsPage->findChild<QTableView *>(QStringLiteral("grid.RTUNITINFO"))
                             : nullptr;
    expect(search != nullptr && bayFilter != nullptr && unitsView != nullptr,
           QStringLiteral("二次设备总览有搜索框和间隔筛选"));
    if (search != nullptr && bayFilter != nullptr && unitsView != nullptr) {
        const int all = unitsView->model()->rowCount();
        search->setText(QStringLiteral("自检装"));
        expect(unitsView->model()->rowCount() == 1 &&
                   unitsView->model()->index(0, 0).data().toString() == QStringLiteral("自检装置"),
               QStringLiteral("二次设备总览按名称筛选"));
        search->clear();
        bayFilter->setCurrentIndex(bayFilter->findData(bayA));
        expect(unitsView->model()->rowCount() == 1, QStringLiteral("二次设备总览按所属间隔筛选"));
        bayFilter->setCurrentIndex(0);
        expect(unitsView->model()->rowCount() == all, QStringLiteral("筛选清掉后列出全部装置"));
        unitsView->sortByColumn(1, Qt::DescendingOrder);
        qlonglong maxId = 0;
        for (int r = 0; r < store->rowCount(QStringLiteral("RTUNITINFO")); ++r) {
            if (sameKey(store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("SITEID")),
                        site)) {
                maxId = qMax(maxId,
                             store->cell(QStringLiteral("RTUNITINFO"), r, QStringLiteral("UNITID"))
                                 .toLongLong());
            }
        }
        expect(unitsView->model()->index(0, 1).data().toString().toLongLong() == maxId,
               QStringLiteral("二次设备总览点表头按单元ID从大到小排（按数，不按字）"));
        unitsView->sortByColumn(-1, Qt::AscendingOrder);
    }

    RecordPage *unitPage =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("db.unit:") + unit));
    ParamForm *form = unitPage != nullptr ? unitPage->forms().value(0) : nullptr;
    RecordGrid *analogGrid = unitPage != nullptr ? unitPage->grids().value(0) : nullptr;
    expect(form != nullptr && analogGrid != nullptr, QStringLiteral("打开自检装置的装置页"));
    if (form == nullptr || analogGrid == nullptr) {
        return;
    }
    const auto editable = [form](const char *column) {
        return form->focusColumn(QLatin1String(column)) &&
               (form->view()->currentIndex().flags() & Qt::ItemIsEditable) != 0;
    };
    expect(!editable("SITEID") && !editable("UNITMODELID") && editable("BAYID"),
           QStringLiteral("装置页的厂站、二次设备模板只读，所属间隔可以改"));
    ParamSpec bayChoice;
    bayChoice.column = QStringLiteral("BAYID");
    bayChoice.kind = ParamKind::Choice;
    bayChoice.source = ParamSource::Bay;
    bayChoice.filterColumn = QStringLiteral("SITEID");
    bayChoice.filterValue = site;
    bool onlySite = true;
    bool hasA = false;
    const QVector<ParamChoice> choices = choicesOf(bayChoice, store);
    for (int i = 0; i < choices.size(); ++i) {
        onlySite = onlySite && !sameKey(choices.at(i).value, otherBay);
        hasA = hasA || sameKey(choices.at(i).value, bayA);
    }
    expect(onlySite && hasA, QStringLiteral("所属间隔的选项只列本厂站的间隔"));

    RecordBuffer *unitBuffer = form->buffer();
    const int bayColumn = unitBuffer->definition()->indexOf(QStringLiteral("BAYID"));
    unitPage->undoStack()->push(RecordBuffer::makeSetCell(unitBuffer, 0, bayColumn, bayB));
    expect(sameKey(analogGrid->rowDefaults().value(QStringLiteral("BAYID")), bayB),
           QStringLiteral("改了间隔还没保存时，新加的点已按新间隔带缺省值"));
    QString saveError;
    expect(unitPage->save(&saveError), QStringLiteral("换间隔后保存：") + saveError);
    const int pointRow =
        store->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), point);
    expect(pointRow >= 0 &&
               sameKey(store->cell(QStringLiteral("RTANALOG"), pointRow, QStringLiteral("BAYID")),
                       bayB) &&
               sameKey(store->cell(QStringLiteral("RTUNITINFO"),
                                   store->findRow(QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), unit),
                                   QStringLiteral("BAYID")),
                       bayB),
           QStringLiteral("换间隔保存后，装置名下的点一起移到新间隔（同一次保存）"));

    unitPage->tabs()->setCurrentWidget(analogGrid);
    window->editAction(EditAction::New)->trigger();
    expect(unitPage->isModified(), QStringLiteral("装置页新加了一个点、还没保存"));
    store->beginBatch();
    for (int r = store->rowCount(QStringLiteral("RTANALOG")) - 1; r >= 0; --r) {
        if (sameKey(store->cell(QStringLiteral("RTANALOG"), r, QStringLiteral("UNITID")), unit)) {
            store->removeRow(QStringLiteral("RTANALOG"), r, &error);
        }
    }
    store->removeRow(QStringLiteral("RTUNITINFO"),
                     store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unit),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("在别处删掉自检装置：") + error);
    settle();
    QString deletedError;
    expect(unitPage->recordDeleted() && !unitPage->isEditable() && !unitPage->isModified() &&
               !unitPage->save(&deletedError) &&
               deletedError.contains(QStringLiteral("已被删除")) &&
               unitPage->pageTitle().contains(QStringLiteral("已删除")),
           QStringLiteral("装置在别处删掉后，打开的装置页标为已删除、不能保存：") + deletedError);
    expect(rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit) == 0,
           QStringLiteral("没有写出挂在已删除装置上的点"));

    RecordBuffer orphan(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit);
    RecordRow orphanRow = store->row(QStringLiteral("RTANALOG"), analogTemplate);
    const TableDef *analogDef = findTable(QStringLiteral("RTANALOG"));
    orphanRow[analogDef->indexOf(analogDef->primaryKey)] =
        store->suggestId(QStringLiteral("RTANALOG"));
    orphanRow[analogDef->indexOf(QStringLiteral("UNITID"))] = unit;
    orphanRow[analogDef->indexOf(QStringLiteral("YCSIGNALNAME"))] = QStringLiteral("自检孤儿点");
    QUndoStack orphanUndo;
    orphanUndo.push(RecordBuffer::makeInsert(&orphan, 0, orphanRow));
    QString orphanError;
    expect(!orphan.save(&orphanError) && orphanError.contains(QStringLiteral("已被删除")) &&
               rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), unit) == 0,
           QStringLiteral("所属装置已被删除时新加的点不写进库，并说明原因：") + orphanError);

    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(
        QStringList() << QStringLiteral("db.unit:") + unit << QStringLiteral("db.units:") + site,
        QString());
    settle();
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
