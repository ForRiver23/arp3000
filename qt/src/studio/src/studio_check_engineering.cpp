#include "studio_check_harness.h"

#include "arp/canvas/picture_page.h"
#include "arp/commcfg/register_studio.h"
#include "arp/studio/config_page.h"
#include "arp/studio/message_log.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_form.h"
#include "arp/studio/param_spec.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_context.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_validator.h"
#include "arp/studio/studio_window.h"
#include "bay_actions.h"
#include "database_pages.h"
#include "field_rules.h"
#include "unit_page.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTabWidget>
#include <QTableView>
#include <QTableWidget>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>

#include <memory>

namespace arp {
namespace studio {
namespace check_detail {

namespace {

/* ------------------------------------------------------------------ 工程主线 */

/* 工程主线里建的间隔与两台装置：一台建时按模板生成点，一台之后在装置页里按需导入。 */
struct FlowBay {
    QString bay;
    QString name;
    QString generated;
    QString later;
};

const char *pointNameColumn(const QString &table) {
    if (table == QLatin1String("RTANALOG")) {
        return "YCSIGNALNAME";
    }
    if (table == QLatin1String("RTDIGITAL")) {
        return "YXSIGNALNAME";
    }
    if (table == QLatin1String("RTCONTROL")) {
        return "CTRLSIGNALNAME";
    }
    if (table == QLatin1String("RTPOWER")) {
        return "YMSIGNALNAME";
    }
    return "YSSIGNALNAME";
}

/* 一台装置在一张点表里的点名（只数挂在 bayId 间隔下的）。 */
QStringList unitPointNames(const StudioStore *store, const QString &table, const QString &unitId,
                           const QString &bayId) {
    QStringList names;
    for (int r = 0; r < store->rowCount(table); ++r) {
        if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), unitId) &&
            sameKey(store->cell(table, r, QStringLiteral("BAYID")), bayId)) {
            names.append(store->cell(table, r, QLatin1String(pointNameColumn(table))));
        }
    }
    return names;
}

bool allPrefixed(const QStringList &names, const QString &prefix) {
    for (int i = 0; i < names.size(); ++i) {
        if (!names.at(i).startsWith(prefix)) {
            return false;
        }
    }
    return !names.isEmpty();
}

/* HTDAYSTORE 里一个点的登记行；没有时 -1。 */
int storeRegistration(const StudioStore *store, const QString &sigType, const QString &sigId) {
    for (int r = 0; r < store->rowCount(QStringLiteral("HTDAYSTORE")); ++r) {
        if (sameKey(store->cell(QStringLiteral("HTDAYSTORE"), r, QStringLiteral("SIGTYPE")),
                    sigType) &&
            sameKey(store->cell(QStringLiteral("HTDAYSTORE"), r, QStringLiteral("SIGID")), sigId)) {
            return r;
        }
    }
    return -1;
}

/* 保存一页，失败时报出原因（原因在保存之后再拼进消息）。 */
bool expectSaved(RecordPage *page, const QString &what) {
    QString error;
    const bool saved = page->save(&error);
    expect(saved, what + error);
    return saved;
}

/* 新建间隔只建间隔；装置在二次设备配置里建、选所属间隔，点描述自动带间隔名（用户
 * 2026-11-25「间隔只创建间隔 间隔内多少设备与设备点表信息均在二次设备内配置」）。 */
FlowBay checkNewBay(StudioApp *app) {
    StudioStore *store = app->store();
    FlowBay flow;
    NewBayRequest request;
    request.name = QStringLiteral("自检 2201 线");
    request.pt = QStringLiteral("2200");
    request.ct = QStringLiteral("600");
    NewBayRequest bad = request;
    bad.name = cellByKey(store, QStringLiteral("CFGBAY"), QStringLiteral("1"), "BAYNAME");
    expect(!newBayProblem(store, QStringLiteral("1"), bad).isEmpty(),
           QStringLiteral("新建间隔：本厂站重名的间隔被拒"));
    bad = request;
    bad.pt = QStringLiteral("abc");
    expect(!newBayProblem(store, QStringLiteral("1"), bad).isEmpty(),
           QStringLiteral("新建间隔：PT 变比不是数被拒"));
    QString error;
    expect(createBayRecord(app->context(), QStringLiteral("1"), request, &flow.bay, &error) &&
               !flow.bay.isEmpty(),
           QStringLiteral("新建间隔：") + error);
    flow.name = request.name;
    expect(
        cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "BAYNAME") == request.name &&
            sameKey(cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "SITEID"),
                    QStringLiteral("1")) &&
            cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "PT").toDouble() == 2200.0 &&
            cellByKey(store, QStringLiteral("CFGBAY"), flow.bay, "CT").toDouble() == 600.0 &&
            rowsWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("BAYID"), flow.bay) == 0,
        QStringLiteral("新建的间隔带名称、厂站与 PT、CT 变比，只建间隔不带装置"));
    NewUnitRequest protect;
    protect.name = QStringLiteral("自检 2201 保护测控");
    protect.bayId = flow.bay;
    protect.modelId = QStringLiteral("1");
    NewUnitRequest terminal = protect;
    terminal.name = QStringLiteral("自检 2201 智能终端");
    terminal.generate = false;
    int created = 0;
    int none = -1;
    expect(createUnitRecord(app->context(), QStringLiteral("1"), protect, &flow.generated, &created,
                            &error) &&
               createUnitRecord(app->context(), QStringLiteral("1"), terminal, &flow.later, &none,
                                &error) &&
               created == 4 && none == 0,
           QStringLiteral("在间隔里建两台装置，一台按模板生成 4 个点、一台先不生成：") + error);
    const QString prefix = request.name + QLatin1Char(' ');
    const QStringList analogs =
        unitPointNames(store, QStringLiteral("RTANALOG"), flow.generated, flow.bay);
    const QStringList digitals =
        unitPointNames(store, QStringLiteral("RTDIGITAL"), flow.generated, flow.bay);
    const QStringList controls =
        unitPointNames(store, QStringLiteral("RTCONTROL"), flow.generated, flow.bay);
    expect(analogs.size() == 2 && digitals.size() == 1 && controls.size() == 1 &&
               allPrefixed(analogs, prefix) && allPrefixed(digitals, prefix) &&
               allPrefixed(controls, prefix),
           QStringLiteral("马上生成的装置按模板建好点，点描述是「间隔名 测点名」：") +
               analogs.join(QLatin1Char('|')));
    expect(rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), flow.later) == 0,
           QStringLiteral("没勾「马上生成」的装置先不建点"));
    return flow;
}

/* 装置页里按需信号导入：同间隔已有的点名不收；改过导入名后收下，保存时写库；再开时都标成已导入。 */
void checkSignalImport(StudioApp *app, StudioWindow *window, const FlowBay &flow) {
    StudioStore *store = app->store();
    UnitPage *page =
        dynamic_cast<UnitPage *>(window->openPage(QStringLiteral("db.unit:") + flow.later));
    expect(page != nullptr &&
               tabTexts(page->tabs()) == words("装置参数 遥测 遥信 遥控 遥脉 遥设 一次设备") &&
               page->pointGrid(QStringLiteral("RTANALOG"))->buffer()->count() == 0,
           QStringLiteral("按需导入的装置的装置页打开，点表还是空的"));
    if (page == nullptr) {
        return;
    }
    std::unique_ptr<SignalImportDialog> dialog(page->createImportDialog(window));
    expect(dialog->importableCount(QStringLiteral("RTANALOG")) == 2 &&
               dialog->importableCount(QStringLiteral("RTDIGITAL")) == 1 &&
               dialog->importableCount(QStringLiteral("RTCONTROL")) == 1,
           QStringLiteral("信号导入：按本装置的模板列出全部可导入的点"));
    QString error;
    expect(!dialog->collect(&error) && error.contains(QStringLiteral("已经有了")),
           QStringLiteral("信号导入：导入名与同间隔别的装置的点重名时不收，并说明：") + error);
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        QTableWidget *view = dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.") +
                                                               QLatin1String(tables[t]));
        for (int r = 0; view != nullptr && r < view->rowCount(); ++r) {
            view->item(r, 4)->setText(view->item(r, 4)->text() + QStringLiteral("（终端）"));
        }
    }
    expect(dialog->collect(&error) && dialog->points().size() == 4,
           QStringLiteral("信号导入：改过导入名后收下 4 个点：") + error);
    expect(
        page->importPoints(dialog->points()) == 4 && page->isModified() &&
            rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), flow.later) == 0,
        QStringLiteral("导入的点进装置页，保存前不写库"));
    expectSaved(page, QStringLiteral("保存信号导入："));
    const QStringList analogs =
        unitPointNames(store, QStringLiteral("RTANALOG"), flow.later, flow.bay);
    expect(analogs.size() == 2 && allPrefixed(analogs, flow.name + QLatin1Char(' ')),
           QStringLiteral("保存后导入的点写进库，挂在所属间隔、名称带间隔名"));
    dialog.reset(page->createImportDialog(window));
    expect(dialog->importableCount(QStringLiteral("RTANALOG")) == 0,
           QStringLiteral("再开信号导入：已经导入的点标成已导入"));
}

/* 一次设备在装置页里配：开关类设备连带位置遥信与遥控，同一次保存写回四处；解绑、删除时引用一并清掉。
 */
void checkEquipLinking(StudioApp *app, UnitPage *page, const FlowBay &flow) {
    StudioStore *store = app->store();
    const QString yx = store->primaryKeyOf(QStringLiteral("RTDIGITAL"),
                                           firstRowWhere(store, QStringLiteral("RTDIGITAL"),
                                                         QStringLiteral("UNITID"), flow.generated));
    const QString yk = store->primaryKeyOf(QStringLiteral("RTCONTROL"),
                                           firstRowWhere(store, QStringLiteral("RTCONTROL"),
                                                         QStringLiteral("UNITID"), flow.generated));
    EquipEdit edit;
    edit.values.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("自检 2201 断路器"));
    edit.values.insert(QStringLiteral("EQUIPDISPLABEL"), QStringLiteral("2201"));
    edit.values.insert(QStringLiteral("EQUIPTYPE"), QStringLiteral("1"));
    edit.values.insert(QStringLiteral("VOLTID"), QStringLiteral("1"));
    edit.values.insert(QStringLiteral("LINKUNITID"), flow.generated);
    edit.stateYx = yx;
    edit.control = yk;
    const QString equip = page->applyEquipEdit(QString(), edit);
    const EquipEdit pending = page->equipEditOf(equip);
    expect(!equip.isEmpty() && pending.stateYx == yx && pending.control == yk &&
               page->equipBuffer()->count() == 1,
           QStringLiteral("一次设备：装置页里添加断路器，位置遥信与遥控一起绑上（还没保存）"));
    expectSaved(page, QStringLiteral("保存一次设备："));
    const QString equips = QStringLiteral("CFGEQUIP");
    expect(sameKey(cellByKey(store, equips, equip, "STATEYXID"), yx) &&
               sameKey(cellByKey(store, equips, equip, "BAYID"), flow.bay) &&
               sameKey(cellByKey(store, equips, equip, "LINKUNITID"), flow.generated) &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "EQUIPID"), equip) &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID"), yk) &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"), equip),
           QStringLiteral(
               "一次设备联动：设备挂在装置所属间隔、关联本装置；STATEYXID、RTDIGITAL.EQUIPID "
               "与 LINKCTRLID、RTCONTROL.EQUIPID 同一次保存写回"));
    edit.stateYx.clear();
    edit.control.clear();
    page->applyEquipEdit(equip, edit);
    expectSaved(page, QStringLiteral("保存一次设备解绑："));
    expect(sameKey(cellByKey(store, equips, equip, "STATEYXID"), QStringLiteral("-1")) &&
               cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID").isEmpty() &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"),
                       QStringLiteral("0")),
           QStringLiteral("一次设备解绑：位置遥信写 -1，旧遥信不再指向遥控，旧遥控的 EQUIPID 回到 "
                          "0（列不许空）"));
    edit.stateYx = yx;
    edit.control = yk;
    page->applyEquipEdit(equip, edit);
    QString error;
    expect(page->removeEquip(equip, &error), QStringLiteral("删除一次设备：") + error);
    expectSaved(page, QStringLiteral("保存删除一次设备："));
    expect(store->findRow(equips, QStringLiteral("EQUIPID"), equip) < 0 &&
               sameKey(cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "EQUIPID"),
                       QStringLiteral("0")) &&
               sameKey(cellByKey(store, QStringLiteral("RTCONTROL"), yk, "EQUIPID"),
                       QStringLiteral("0")) &&
               cellByKey(store, QStringLiteral("RTDIGITAL"), yx, "LINKCTRLID").isEmpty(),
           QStringLiteral("删除绑着点的一次设备：点上的引用先清掉，同一次保存删掉设备"));
}

/* 装置页的变比与历史存储：所属间隔的 PT×CT 写进选中点的变比；存储方式、周期改了，同一次保存登记
 * HTDAYSTORE。 */
void checkRatioAndStorage(StudioApp *app, UnitPage *page, const FlowBay &flow) {
    StudioStore *store = app->store();
    RecordGrid *analog = page->pointGrid(QStringLiteral("RTANALOG"));
    RecordBuffer *buffer = analog->buffer();
    const int ratioColumn = buffer->definition()->indexOf(QStringLiteral("PTORCT"));
    QList<int> lines;
    for (int i = 0; i < buffer->count(); ++i) {
        lines << i;
    }
    QString error;
    expect(page->applyRatio(analog, lines, UnitPage::Ratio::PtCt, &error) && lines.size() == 2 &&
               buffer->value(0, ratioColumn).toDouble() == 1320000.0 &&
               buffer->value(lines.last(), ratioColumn).toDouble() == 1320000.0,
           QStringLiteral("应用间隔变比：所属间隔的 PT×CT 写进选中遥测的变比：") + error);
    expect(!page->applyRatio(page->pointGrid(QStringLiteral("RTDIGITAL")), QList<int>() << 0,
                             UnitPage::Ratio::Pt, &error),
           QStringLiteral("变比不能用在遥信上"));
    expect(!page->applyStorage(analog, lines, 1, 7, &error) && !error.isEmpty(),
           QStringLiteral("分钟级存储的周期不能整除 1440 时被拒：") + error);
    expect(page->applyStorage(analog, QList<int>() << 0 << 1, 1, 15, &error),
           QStringLiteral("批量设置历史存储：分钟级 15 分钟：") + error);
    RecordGrid *power = page->pointGrid(QStringLiteral("RTPOWER"));
    RecordRow pulse = power->buffer()->newRow(power->rowDefaults());
    const TableDef *powerDef = power->buffer()->definition();
    pulse[powerDef->indexOf(QStringLiteral("UNITID"))] = flow.generated;
    pulse[powerDef->indexOf(QStringLiteral("YMSIGNALNAME"))] =
        flow.name + QStringLiteral(" 正向有功电度");
    page->undoStack()->push(
        RecordBuffer::makeInsert(power->buffer(), power->buffer()->count(), pulse));
    expect(page->applyStorage(power, QList<int>() << power->buffer()->count() - 1, 2, 10, &error),
           QStringLiteral("遥脉设置秒级存储：") + error);
    const QString first = buffer->keyOf(0);
    const QString pulseId = power->buffer()->keyOf(power->buffer()->count() - 1);
    expectSaved(page, QStringLiteral("保存变比与存储："));
    const QString reg = QStringLiteral("HTDAYSTORE");
    const int yc = storeRegistration(store, QStringLiteral("1"), first);
    const int ym = storeRegistration(store, QStringLiteral("3"), pulseId);
    expect(
        yc >= 0 &&
            sameKey(store->cell(reg, yc, QStringLiteral("STOREMODE")), QStringLiteral("1")) &&
            sameKey(store->cell(reg, yc, QStringLiteral("STOREPERIOD")), QStringLiteral("15")) &&
            store->cell(reg, yc, QStringLiteral("BAYNAME")) == flow.name &&
            store->cell(reg, yc, QStringLiteral("SIGNAME")) ==
                cellByKey(store, QStringLiteral("RTANALOG"), first, "YCSIGNALNAME") &&
            !store->cell(reg, yc, QStringLiteral("SITENAME")).isEmpty(),
        QStringLiteral("保存时登记 HTDAYSTORE：遥测（SIGTYPE 1）、分钟级 15 分钟、带厂站和间隔名"));
    expect(
        ym >= 0 && sameKey(store->cell(reg, ym, QStringLiteral("STOREMODE")), QStringLiteral("2")),
        QStringLiteral("保存时登记 HTDAYSTORE：遥脉（SIGTYPE 3）秒级"));
    expect(cellByKey(store, QStringLiteral("RTANALOG"), first, "PTORCT").toDouble() == 1320000.0,
           QStringLiteral("变比随同一次保存写库"));
    expect(page->applyStorage(analog, QList<int>() << 0, 0, 0, &error),
           QStringLiteral("改成不存储：") + error);
    page->undoStack()->push(
        RecordBuffer::makeRemove(power->buffer(), power->buffer()->count() - 1));
    expectSaved(page, QStringLiteral("保存改成不存储与删点："));
    expect(storeRegistration(store, QStringLiteral("1"), first) < 0 &&
               storeRegistration(store, QStringLiteral("3"), pulseId) < 0 &&
               storeRegistration(store, QStringLiteral("1"), buffer->keyOf(1)) >= 0,
           QStringLiteral("改成不存储、删掉的点：登记一起删，其余的留着"));
}

/* 二次设备快捷操作与间隔自身操作：二次设备可直接按装置五遥信号导入、添加一次设备；
 * 间隔复制、粘贴、查找替换保持正常工作。 */
void checkBayActions(StudioApp *app, const FlowBay &flow) {
    StudioStore *store = app->store();
    EquipEdit edit;
    edit.values.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("自检 2201 刀闸"));
    edit.values.insert(QStringLiteral("EQUIPTYPE"), QStringLiteral("2"));
    edit.values.insert(QStringLiteral("LINKUNITID"), flow.later);
    QString equip;
    QString error;
    expect(
        insertBayEquip(store, flow.bay, edit, &equip, &error) &&
            sameKey(cellByKey(store, QStringLiteral("CFGEQUIP"), equip, "BAYID"), flow.bay) &&
            sameKey(cellByKey(store, QStringLiteral("CFGEQUIP"), equip, "LINKUNITID"), flow.later),
        QStringLiteral("二次设备添加一次设备：设备挂在装置所属间隔下、关联该装置，直接写库：") +
            error);
    NewUnitRequest spare;
    spare.name = QStringLiteral("自检 2201 备用装置");
    spare.bayId = flow.bay;
    spare.modelId = QStringLiteral("1");
    spare.generate = false;
    QString spareId;
    expect(createUnitRecord(app->context(), QStringLiteral("1"), spare, &spareId, nullptr, &error),
           QStringLiteral("二次设备里新建一台不生成点的装置：") + error);
    std::unique_ptr<SignalImportDialog> dialog(
        createUnitImportDialog(app->context(), spareId, nullptr));
    QTableWidget *analogs =
        dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.RTANALOG"));
    for (int r = 0; analogs != nullptr && r < analogs->rowCount(); ++r) {
        analogs->item(r, 4)->setText(analogs->item(r, 4)->text() + QStringLiteral("（备用）"));
    }
    const char *others[] = {"RTDIGITAL", "RTCONTROL"};
    for (size_t t = 0; t < sizeof(others) / sizeof(others[0]); ++t) {
        QTableWidget *view = dialog->findChild<QTableWidget *>(QStringLiteral("signalImport.") +
                                                               QLatin1String(others[t]));
        for (int r = 0; view != nullptr && r < view->rowCount(); ++r) {
            view->item(r, 0)->setCheckState(Qt::Unchecked);
        }
    }
    expect(dialog->collect(&error) && dialog->points().size() == 2 &&
               insertBaySignals(store, flow.bay, spareId, dialog->points(), &error) == 2 &&
               rowsWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), spareId) == 2,
           QStringLiteral("二次设备五遥信号导入：直接按装置打开导入框、勾两个遥测直接写库：") +
               error);
    // 不属于任何间隔的公用装置也可直接打开信号导入并写库。
    const int spareAnalog =
        firstRowWhere(store, QStringLiteral("RTANALOG"), QStringLiteral("UNITID"), spareId);
    expect(
        setBayUnits(store, flow.bay, QStringList() << flow.generated << flow.later, &error) &&
            !sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), spareId, "BAYID"), flow.bay) &&
            spareAnalog >= 0 &&
            !sameKey(store->cell(QStringLiteral("RTANALOG"), spareAnalog, QStringLiteral("BAYID")),
                     flow.bay) &&
            sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), flow.later, "BAYID"), flow.bay),
        QStringLiteral("装置移出间隔时，名下的点跟着移出间隔：") + error);
    dialog.reset(createUnitImportDialog(app->context(), spareId, nullptr));
    expect(dialog->importableCount(QStringLiteral("RTANALOG")) == 0 &&
               dialog->importableCount(QStringLiteral("RTDIGITAL")) == 1,
           QStringLiteral("不属于间隔的装置打开五遥信号导入：已导遥测标已导入、未导遥信可继续导"));
    expect(insertBaySignals(store, QString(), spareId, QVector<ImportedPoint>(), &error) == 0,
           QStringLiteral("不属于间隔的装置执行信号导入写库不报空间隔错误：") + error);
    expect(setBayUnits(store, flow.bay, QStringList() << flow.generated << flow.later << spareId,
                       &error) &&
               sameKey(cellByKey(store, QStringLiteral("RTUNITINFO"), spareId, "BAYID"), flow.bay),
           QStringLiteral("装置归回间隔：") + error);
    QString copyId;
    expect(copyBay(store, flow.bay, QStringLiteral("1"), &copyId, &error) &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "BAYNAME") ==
                   flow.name + QStringLiteral(" 副本") &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "PT").toDouble() == 2200.0 &&
               rowsWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("BAYID"), copyId) == 0,
           QStringLiteral("间隔右键复制、粘贴：照抄间隔参数，名称加「副本」，不带装置：") + error);
    expect(moveBayToSite(store, copyId, QStringLiteral("1"), &error) &&
               replaceBayNames(store, QStringLiteral("1"), QStringLiteral(" 副本"),
                               QStringLiteral(" 备用"), &error) == 1 &&
               cellByKey(store, QStringLiteral("CFGBAY"), copyId, "BAYNAME") ==
                   flow.name + QStringLiteral(" 备用"),
           QStringLiteral("间隔右键查找替换：本站间隔名称里的字全部换掉：") + error);
    store->beginBatch();
    store->removeRow(QStringLiteral("CFGBAY"),
                     store->findRow(QStringLiteral("CFGBAY"), QStringLiteral("BAYID"), copyId),
                     &error);
    const char *const tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL", "RTPOWER", "ARPSET"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        const QString table = QLatin1String(tables[t]);
        for (int r = store->rowCount(table) - 1; r >= 0; --r) {
            if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), spareId)) {
                store->removeRow(table, r, &error);
            }
        }
    }
    store->removeRow(
        QStringLiteral("RTUNITINFO"),
        store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), spareId), &error);
    store->removeRow(QStringLiteral("CFGEQUIP"),
                     store->findRow(QStringLiteral("CFGEQUIP"), QStringLiteral("EQUIPID"), equip),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("清掉自检备用装置和刀闸：") + error);
}

/* 服务器运行参数（对齐 NS3000）：单 / 双服务器、单 /
 * 双前置是下拉；默认主服务器只列服务器；校时设置列前置逻辑号。 */
void checkServerParams(StudioApp *app) {
    const QVector<ParamSpec> specs = sysParamSpecs(QStringLiteral("server"));
    const auto specOf = [&specs](const char *column) {
        for (int i = 0; i < specs.size(); ++i) {
            if (specs.at(i).column == QLatin1String(column)) {
                return specs.at(i);
            }
        }
        return ParamSpec();
    };
    const auto values = [app](const ParamSpec &spec) {
        QStringList list;
        const QVector<ParamChoice> choices = choicesOf(spec, app->store());
        for (int i = 0; i < choices.size(); ++i) {
            list << choices.at(i).value;
        }
        return list;
    };
    expect(specOf("SERVERMODE").kind == ParamKind::Choice &&
               values(specOf("SERVERMODE")) == words("0 1") &&
               specOf("FRONTERMODE").kind == ParamKind::Choice &&
               values(specOf("FRONTERMODE")) == words("0 1"),
           QStringLiteral("主备服务器、主备前置机模式是「否 / 是」下拉"));
    QStringList servers;
    const StudioStore *store = app->store();
    for (int r = 0; r < store->rowCount(QStringLiteral("RTNODEINFO")); ++r) {
        if (store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODETYPE")).trimmed() ==
            QLatin1String("2")) {
            servers << store->cell(QStringLiteral("RTNODEINFO"), r, QStringLiteral("NODENAME"));
        }
    }
    expect(!servers.isEmpty() && values(specOf("DEFAULTMAINSERVER")) == servers,
           QStringLiteral("默认主服务器只列服务器类节点：") +
               values(specOf("DEFAULTMAINSERVER")).join(QLatin1Char('|')));
    const QStringList fronts = values(specOf("CHECKTIMEALIAFRONTER"));
    expect(fronts.contains(QStringLiteral("0")) && fronts.contains(QStringLiteral("10")) &&
               !fronts.contains(QStringLiteral("1")) && !fronts.contains(QStringLiteral("3")),
           QStringLiteral("后台校时设置列「不接受校时」与前置逻辑号，不列服务器和操作员站：") +
               fronts.join(QLatin1Char('|')));
}

/* 信号树：不属于间隔的公用装置单列「未归属间隔」组；遥控、遥调按控制类别（CONTROLTYPE）分。 */
void checkSignalTreeGroups(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    QHash<QString, QString> values;
    values.insert(QStringLiteral("UNITNAME"), QStringLiteral("自检公用测控"));
    values.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    values.insert(QStringLiteral("BAYID"), QStringLiteral("0"));
    const QString unit = insertCopy(store, QStringLiteral("RTUNITINFO"),
                                    firstRowWhere(store, QStringLiteral("RTUNITINFO"),
                                                  QStringLiteral("UNITID"), QStringLiteral("1")),
                                    values);
    const int controlTemplate = firstRowWhere(store, QStringLiteral("RTCONTROL"),
                                              QStringLiteral("UNITID"), QStringLiteral("1"));
    values.clear();
    values.insert(QStringLiteral("UNITID"), unit);
    values.insert(QStringLiteral("BAYID"), QStringLiteral("0"));
    values.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("自检公用遥控"));
    values.insert(QStringLiteral("CONTROLTYPE"), QStringLiteral("1"));
    const QString switching =
        insertCopy(store, QStringLiteral("RTCONTROL"), controlTemplate, values);
    values.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("自检公用遥调"));
    values.insert(QStringLiteral("CONTROLTYPE"), QStringLiteral("5"));
    const QString regulating =
        insertCopy(store, QStringLiteral("RTCONTROL"), controlTemplate, values);
    settle();
    NavigatorTree *tree = window->findChild<NavigatorTree *>(QStringLiteral("nav.signals"));
    QHash<QString, QTreeWidgetItem *> items;
    for (QTreeWidgetItemIterator it(tree != nullptr ? tree->tree() : nullptr);
         tree != nullptr && *it != nullptr; ++it) {
        items.insert(NavigatorTree::nodeKeyOf(*it), *it);
    }
    QTreeWidgetItem *loose = items.value(QStringLiteral("sig.bay.none:1"));
    QTreeWidgetItem *unitItem = items.value(QStringLiteral("sig.unit:") + unit);
    expect(loose != nullptr && loose->text(0) == QStringLiteral("未归属间隔") &&
               unitItem != nullptr && unitItem->parent() == loose,
           QStringLiteral("信号树：不属于间隔的公用装置列在「未归属间隔」组下"));
    QTreeWidgetItem *yk = items.value(QStringLiteral("sig.point:RTCONTROL:") + switching);
    QTreeWidgetItem *yt = items.value(QStringLiteral("sig.point:RTCONTROL:") + regulating);
    expect(yk != nullptr && yt != nullptr && yk->parent()->text(0) == QStringLiteral("遥控") &&
               yt->parent()->text(0) == QStringLiteral("遥调"),
           QStringLiteral("信号树：CONTROLTYPE 0～3 列在遥控下，4～7 列在遥调下"));
    QString error;
    store->beginBatch();
    store->removeRow(
        QStringLiteral("RTCONTROL"),
        store->findRow(QStringLiteral("RTCONTROL"), QStringLiteral("CTRLSIGNALID"), regulating),
        &error);
    store->removeRow(
        QStringLiteral("RTCONTROL"),
        store->findRow(QStringLiteral("RTCONTROL"), QStringLiteral("CTRLSIGNALID"), switching),
        &error);
    store->removeRow(QStringLiteral("RTUNITINFO"),
                     store->findRow(QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), unit),
                     &error);
    expect(store->endBatch(&error), QStringLiteral("清掉自检公用装置：") + error);
}

/* 对上通讯：调度转发表批量加信号，调度序号接着编、一次撤销，不在点表里的跳过。 */
void checkForwardBatch(StudioApp *app, StudioWindow *window, const FlowBay &flow) {
    StudioStore *store = app->store();
    RecordPage *page = qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.dd:1")));
    RecordGrid *grid = nullptr;
    for (int i = 0; page != nullptr && i < page->grids().size(); ++i) {
        if (page->grids().at(i)->buffer()->table() == QLatin1String("CFGDIAODUSIG")) {
            grid = page->grids().at(i);
        }
    }
    bool hasBatch = false;
    const QList<QAction *> actions =
        page != nullptr ? page->recordToolBar()->actions() : QList<QAction *>();
    for (int i = 0; i < actions.size(); ++i) {
        hasBatch = hasBatch || actions.at(i)->objectName() == QLatin1String("comm.dd.batchAdd");
    }
    expect(grid != nullptr && hasBatch, QStringLiteral("调度转发页有转发表和「批量添加信号…」"));
    if (grid == nullptr) {
        return;
    }
    RecordBuffer *buffer = grid->buffer();
    const int seqColumn = buffer->definition()->indexOf(QStringLiteral("DDSEQID"));
    const int typeColumn = buffer->definition()->indexOf(QStringLiteral("SIGTYPE"));
    qlonglong seq = 0;
    for (int i = 0; i < buffer->count(); ++i) {
        seq = qMax(seq, buffer->value(i, seqColumn).toLongLong());
    }
    const int before = buffer->count();
    const int undoBefore = page->undoStack()->count();
    QList<QPair<QString, QString> > points;
    const char *tables[] = {"RTANALOG", "RTDIGITAL", "RTCONTROL"};
    for (size_t t = 0; t < sizeof(tables) / sizeof(tables[0]); ++t) {
        const QString table = QLatin1String(tables[t]);
        for (int r = 0; r < store->rowCount(table); ++r) {
            if (sameKey(store->cell(table, r, QStringLiteral("UNITID")), flow.generated)) {
                points << qMakePair(table, store->primaryKeyOf(table, r));
            }
        }
    }
    points << qMakePair(QStringLiteral("RTANALOG"), QStringLiteral("987654321"));
    const int added = arp::commcfg::appendForwardSignals(page, points);
    QStringList seqs;
    QStringList types;
    for (int i = before; i < buffer->count(); ++i) {
        seqs << buffer->value(i, seqColumn);
        types << buffer->value(i, typeColumn);
    }
    expect(
        added == 4 && buffer->count() == before + 4 && page->undoStack()->count() == undoBefore + 1,
        QStringLiteral("对上批量加转发信号：一次加 4 条、一次撤销，不在点表里的跳过"));
    expect(seqs == (QStringList() << QString::number(seq + 1) << QString::number(seq + 2)
                                  << QString::number(seq + 3) << QString::number(seq + 4)) &&
               types == words("1 1 2 4"),
           QStringLiteral(
               "批量加的转发信号调度序号接着编，信号类型按点表（1 遥测、2 遥信、4 遥控）：") +
               seqs.join(QLatin1Char(' ')));
    page->undoStack()->undo();
    expect(buffer->count() == before, QStringLiteral("撤销一次去掉整批转发信号"));
}

}  // namespace

void checkEngineeringFlow(StudioApp *app, StudioWindow *window) {
    const FlowBay flow = checkNewBay(app);
    if (flow.generated.isEmpty() || flow.later.isEmpty()) {
        return;
    }
    checkSignalImport(app, window, flow);
    UnitPage *page =
        dynamic_cast<UnitPage *>(window->openPage(QStringLiteral("db.unit:") + flow.generated));
    expect(page != nullptr, QStringLiteral("打开按模板生成了点的装置的装置页"));
    if (page != nullptr) {
        checkEquipLinking(app, page, flow);
        checkRatioAndStorage(app, page, flow);
    }
    checkBayActions(app, flow);
    checkServerParams(app);
    checkSignalTreeGroups(app, window);
    checkForwardBatch(app, window, flow);
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList() << QStringLiteral("db.unit:") + flow.generated
                                     << QStringLiteral("db.unit:") + flow.later
                                     << QStringLiteral("comm.dd:1"),
                       QString());
    settle();
}

void checkSeqInNodeAndValidators(StudioApp *app, StudioWindow *window) {
    // 1) P0-5：信号位掩码与限值/互斥规则（含 0.0 下限合法、死区重叠拒绝、延时/计次互斥）。
    {
        const TableDef *ycDef = findTable(QStringLiteral("RTANALOG"));
        const TableDef *yxDef = findTable(QStringLiteral("RTDIGITAL"));
        StudioStore tmp;
        RecordRow ycOk = tmp.blankRow(QStringLiteral("RTANALOG"));
        ycOk[ycDef->indexOf(QStringLiteral("YCSIGNALID"))] = QStringLiteral("1");
        ycOk[ycDef->indexOf(QStringLiteral("YCSIGNALNAME"))] = QStringLiteral("正常遥测");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMAVAILBLE"))] = QStringLiteral("3");  // 上限 + 下限
        ycOk[ycDef->indexOf(QStringLiteral("ALARMTOP"))] = QStringLiteral("100");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))] = QStringLiteral("0");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMTOPDEATH"))] = QStringLiteral("5");
        ycOk[ycDef->indexOf(QStringLiteral("ALARMBOTTOMDEATH"))] = QStringLiteral("5");
        expect(checkSignalRowRules(QStringLiteral("RTANALOG"), ycOk).isEmpty(),
               QStringLiteral("P0-5：ALARMAVAILBLE=0x03 且下限 0.0、上限 100 合法"));

        RecordRow ycBadOrder = ycOk;
        ycBadOrder[ycDef->indexOf(QStringLiteral("ALARMTOP"))] = QStringLiteral("50");
        ycBadOrder[ycDef->indexOf(QStringLiteral("ALARMBOTTOM"))] = QStringLiteral("60");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadOrder).isEmpty(),
               QStringLiteral("P0-5：上限小于下限时拒绝"));

        RecordRow ycBadDeadband = ycOk;
        ycBadDeadband[ycDef->indexOf(QStringLiteral("ALARMTOPDEATH"))] = QStringLiteral("60");
        ycBadDeadband[ycDef->indexOf(QStringLiteral("ALARMBOTTOMDEATH"))] = QStringLiteral("50");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadDeadband).isEmpty(),
               QStringLiteral("P0-5：上下限死区重叠时拒绝"));

        RecordRow ycBadChange = ycOk;
        ycBadChange[ycDef->indexOf(QStringLiteral("ALARMAVAILBLE"))] = QStringLiteral("16");
        ycBadChange[ycDef->indexOf(QStringLiteral("ALARMCHANGEVALUE"))] = QStringLiteral("0");
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadChange).isEmpty(),
               QStringLiteral("P0-5：投入差值告警(0x10)但差值<=0 时拒绝"));

        RecordRow ycBadProp = ycOk;
        ycBadProp[ycDef->indexOf(QStringLiteral("PROPERTY"))] = QStringLiteral("9");  // 0x08 | 0x01
        expect(!checkSignalRowRules(QStringLiteral("RTANALOG"), ycBadProp).isEmpty(),
               QStringLiteral("P0-5：PROPERTY 计算量(0x08)与通道采集(0x01)互斥"));

        RecordRow yxOk = tmp.blankRow(QStringLiteral("RTDIGITAL"));
        yxOk[yxDef->indexOf(QStringLiteral("YXSIGNALID"))] = QStringLiteral("1");
        yxOk[yxDef->indexOf(QStringLiteral("YXSIGNALNAME"))] = QStringLiteral("正常遥信");
        yxOk[yxDef->indexOf(QStringLiteral("ALARMFLAGOPEN"))] = QStringLiteral("15");
        yxOk[yxDef->indexOf(QStringLiteral("ALARMFLAGCLOSE"))] = QStringLiteral("5");
        expect(checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxOk).isEmpty(),
               QStringLiteral("P0-5：遥信 4 位告警掩码 0..15 合法"));

        RecordRow yxBadMutex = yxOk;
        yxBadMutex[yxDef->indexOf(QStringLiteral("DELAYALARMONFLAG"))] = QStringLiteral("1");
        yxBadMutex[yxDef->indexOf(QStringLiteral("FILTERALARMONFLAG"))] = QStringLiteral("1");
        expect(!checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxBadMutex).isEmpty(),
               QStringLiteral("P0-5：遥信延时告警与计次过滤严格互斥"));

        RecordRow yxBadMask = yxOk;
        yxBadMask[yxDef->indexOf(QStringLiteral("ALARMFLAGOPEN"))] = QStringLiteral("16");
        expect(!checkSignalRowRules(QStringLiteral("RTDIGITAL"), yxBadMask).isEmpty(),
               QStringLiteral("P0-5：遥信告警掩码越界(>15)拒绝"));

        expect(formatAlarmAvailableMask(0x13).contains(QStringLiteral("上限")) &&
                   formatAlarmAvailableMask(0x13).contains(QStringLiteral("下限")) &&
                   formatAlarmAvailableMask(0x13).contains(QStringLiteral("差值")) &&
                   formatDigitalAlarmFlagMask(0x05).contains(QStringLiteral("推画面")) &&
                   formatDigitalAlarmFlagMask(0x05).contains(QStringLiteral("告警窗")) &&
                   formatSignalPropertyMask(0x21, true).contains(QStringLiteral("取反")),
               QStringLiteral("P0-5：位掩码文案格式化正确"));
    }

    // 2) P0-4：SEQINNODE
    // 全量重算器（主备双机共享槽位、模板全集排序、合成双点、遥控合跳停、幂等性）。
    {
        StudioStore store;
        QString err;
        const auto addRow = [&store, &err](const char *table,
                                           const QHash<QString, QString> &vals) -> bool {
            const QString t = QLatin1String(table);
            const TableDef *def = findTable(t);
            RecordRow row = store.blankRow(t);
            for (QHash<QString, QString>::const_iterator it = vals.constBegin();
                 it != vals.constEnd(); ++it) {
                row[def->indexOf(it.key())] = it.value();
            }
            return store.appendFixture(t, row, &err);
        };
        QHash<QString, QString> site;
        site.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        site.insert(QStringLiteral("SITENAME"), QStringLiteral("合成站"));
        expect(addRow("CFGSITE", site), QStringLiteral("SEQINNODE 夹具厂站：") + err);

        QHash<QString, QString> bay;
        bay.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        bay.insert(QStringLiteral("BAYNAME"), QStringLiteral("合成间隔"));
        bay.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        expect(addRow("CFGBAY", bay), QStringLiteral("SEQINNODE 夹具间隔：") + err);

        QHash<QString, QString> model;
        model.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        model.insert(QStringLiteral("UNITMODELNAME"), QStringLiteral("M_SEQ"));
        model.insert(QStringLiteral("UNITTYPE"), QStringLiteral("1"));
        expect(addRow("CFGUNITMODEL", model), QStringLiteral("SEQINNODE 夹具模板：") + err);

        const TableDef &ptDef = unitModelPointTable();
        QVector<RecordRow> tplPts;
        const auto mkTpl = [&ptDef](int id, const char *col, const char *val) {
            RecordRow r(ptDef.columns.size());
            r[ptDef.indexOf(QStringLiteral("ID"))] = QString::number(id);
            r[ptDef.indexOf(QLatin1String(col))] = QLatin1String(val);
            return r;
        };
        tplPts << mkTpl(1, "YCTYPE", "1") << mkTpl(2, "YCTYPE", "1") << mkTpl(3, "YXTYPE", "1")
               << mkTpl(4, "YXTYPE", "1") << mkTpl(5, "YKTYPE", "1") << mkTpl(6, "YKTYPE", "1")
               << mkTpl(7, "YMTYPE", "1") << mkTpl(8, "YSTYPE", "1");
        expect(store.saveModelPoints(QStringLiteral("M_SEQ"), tplPts, &err),
               QStringLiteral("SEQINNODE 模板点表写入：") + err);

        // 主备双机（UNITID=101, 102，共用 UNITLOGICID=1）与独立装置（UNITID=103，UNITLOGICID=2）
        const int uIds[] = {101, 102, 103};
        const int uLogics[] = {1, 1, 2};
        for (int i = 0; i < 3; ++i) {
            QHash<QString, QString> u;
            u.insert(QStringLiteral("UNITID"), QString::number(uIds[i]));
            u.insert(QStringLiteral("UNITNAME"), QStringLiteral("装置%1").arg(uIds[i]));
            u.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
            u.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
            u.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
            u.insert(QStringLiteral("UNITLOGICID"), QString::number(uLogics[i]));
            u.insert(QStringLiteral("UNITLOGICNAME"), QStringLiteral("逻辑装置%1").arg(uLogics[i]));
            u.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
            expect(addRow("RTUNITINFO", u), QStringLiteral("SEQINNODE 夹具装置：") + err);
        }
        // 为主备机 101/102 和 103 分别放遥测点 1、2（故意倒序插入），验证模板槽位与双机共享
        const int ycUnit[] = {101, 102, 103};
        const int ycPt[] = {2, 2, 1};
        for (int i = 0; i < 3; ++i) {
            QHash<QString, QString> yc;
            yc.insert(QStringLiteral("YCSIGNALID"), QString::number(i + 1));
            yc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("遥测%1").arg(i + 1));
            yc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
            yc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
            yc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
            yc.insert(QStringLiteral("UNITID"), QString::number(ycUnit[i]));
            yc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
            yc.insert(QStringLiteral("POINTID"), QString::number(ycPt[i]));
            expect(addRow("RTANALOG", yc), QStringLiteral("SEQINNODE 夹具遥测：") + err);
        }
        // 合成双点遥信（CLOSEPOINTID=3, OPENPOINTID=4）与带急停的遥控（CLOSE=5, TRIP=6, STOP=99）
        QHash<QString, QString> yx;
        yx.insert(QStringLiteral("YXSIGNALID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("YXSIGNALNAME"), QStringLiteral("双点位置"));
        yx.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        yx.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        yx.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        yx.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        yx.insert(QStringLiteral("POINTID"), QStringLiteral("3"));
        yx.insert(QStringLiteral("CLOSEPOINTID"), QStringLiteral("3"));
        yx.insert(QStringLiteral("OPENPOINTID"), QStringLiteral("4"));
        expect(addRow("RTDIGITAL", yx), QStringLiteral("SEQINNODE 夹具遥信：") + err);

        QHash<QString, QString> yk;
        yk.insert(QStringLiteral("CTRLSIGNALID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("调压遥控"));
        yk.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        yk.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        yk.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        yk.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        yk.insert(QStringLiteral("CLOSEPOINTID"), QStringLiteral("5"));
        yk.insert(QStringLiteral("TRIPPOINTID"), QStringLiteral("6"));
        yk.insert(QStringLiteral("STOPPOINTID"), QStringLiteral("99"));
        expect(addRow("RTCONTROL", yk), QStringLiteral("SEQINNODE 夹具遥控：") + err);

        SeqInNodeReport rep1;
        expect(rebuildSeqInNode(&store, QString(), &rep1, &err) && rep1.nodesProcessed == 1 &&
                   rep1.unitsProcessed == 3 && rep1.totalUpdated() > 0,
               QStringLiteral("P0-4：首次 SEQINNODE 重算成功：") + err);
        expect(store.cell(QStringLiteral("RTUNITINFO"), 0, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTUNITINFO"), 1, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTUNITINFO"), 2, QStringLiteral("UNITINNODESEQID")) ==
                       QLatin1String("2"),
               QStringLiteral("P0-4：主备双机共享节点内装置序 1，独立装置排 2"));
        expect(store.cell(QStringLiteral("RTANALOG"), 0, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTANALOG"), 1, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTANALOG"), 2, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("3"),
               QStringLiteral("P0-4：模板点 2 在双机均得 SEQINNODE=2，下一逻辑装置点 1 紧接得 3"));
        expect(store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("SEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("CLOSESEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTDIGITAL"), 0, QStringLiteral("OPENSEQINNODE")) ==
                       QLatin1String("2"),
               QStringLiteral("P0-4：合成双点遥信 CLOSESEQINNODE/OPENSEQINNODE 精确映射"));
        expect(store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("CLOSESEQINNODE")) ==
                       QLatin1String("1") &&
                   store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("TRIPSEQINNODE")) ==
                       QLatin1String("2") &&
                   store.cell(QStringLiteral("RTCONTROL"), 0, QStringLiteral("STOPSEQINNODE")) ==
                       QLatin1String("3"),
               QStringLiteral("P0-4：遥控合/分/急停三序号精确映射（含模板外扩展急停槽位）"));

        SeqInNodeReport rep2;
        expect(rebuildSeqInNode(&store, QString(), &rep2, &err) && rep2.totalUpdated() == 0,
               QStringLiteral("P0-4：二次重算严格幂等（0 行更新）"));

        // 3) P0-6：StudioValidator 9 类全库校验规则命中与结构化定位键。
        QHash<QString, QString> eq1;
        eq1.insert(QStringLiteral("EQUIPID"), QStringLiteral("1"));
        eq1.insert(QStringLiteral("EQUIPNAME"), QStringLiteral("断路器A"));
        eq1.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        eq1.insert(QStringLiteral("STATEYXID"), QStringLiteral("9999"));  // 悬空 FK
        eq1.insert(QStringLiteral("WFEQUIPSN"), QStringLiteral("SN-001"));
        addRow("CFGEQUIP", eq1);

        QHash<QString, QString> chDupYc;
        chDupYc.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("98"));
        chDupYc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("通道冲突遥测"));
        chDupYc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        chDupYc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        chDupYc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        chDupYc.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        chDupYc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        chDupYc.insert(QStringLiteral("POINTID"), QStringLiteral("2"));  // 与遥测 1 通道重占
        addRow("RTANALOG", chDupYc);

        QHash<QString, QString> badYc;
        badYc.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("99"));
        badYc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("遥测1"));  // 同间隔重名
        badYc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        badYc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        badYc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        badYc.insert(QStringLiteral("UNITID"), QStringLiteral("101"));
        badYc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        badYc.insert(QStringLiteral("POINTID"), QStringLiteral("2"));
        badYc.insert(QStringLiteral("YCSN"), QStringLiteral("SN-001"));  // 与 WFEQUIPSN 跨表冲突
        badYc.insert(QStringLiteral("PROPERTY"), QStringLiteral("8"));   // 计算量但 CALCID=0
        addRow("RTANALOG", badYc);

        QHash<QString, QString> badUnit;
        badUnit.insert(QStringLiteral("UNITID"), QStringLiteral("104"));
        badUnit.insert(QStringLiteral("UNITNAME"), QStringLiteral("双机冲突装置"));
        badUnit.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
        badUnit.insert(QStringLiteral("UNITLOGICID"), QStringLiteral("1"));
        badUnit.insert(QStringLiteral("UNITLOGICNAME"), QStringLiteral("写错的逻辑名"));
        badUnit.insert(QStringLiteral("UNITMODELID"), QStringLiteral("10"));
        badUnit.insert(QStringLiteral("IPA"), QStringLiteral("999.0.0.1"));  // 非法 IPv4
        addRow("RTUNITINFO", badUnit);

        const QVector<ValidationIssue> issues = validateDatabaseConfig(&store);
        QSet<QString> ruleIds;
        bool allHaveText = true;
        for (int i = 0; i < issues.size(); ++i) {
            ruleIds.insert(issues.at(i).ruleId);
            if (issues.at(i).text.isEmpty()) {
                allHaveText = false;
            }
        }
        expect(
            allHaveText && ruleIds.contains(QStringLiteral("DB.FK")) &&
                ruleIds.contains(QStringLiteral("DB.DUP_NAME")) &&
                ruleIds.contains(QStringLiteral("DB.CH_CONFLICT")) &&
                ruleIds.contains(QStringLiteral("DB.UNIT_NET")) &&
                ruleIds.contains(QStringLiteral("DB.TWIN_UNIT")) &&
                ruleIds.contains(QStringLiteral("DB.SN_UNIQUE")) &&
                ruleIds.contains(QStringLiteral("DB.CALC_REF")),
            QStringLiteral(
                "P0-6：StudioValidator "
                "命中悬空外键/同级重名/通道重占/非法IP/双机逻辑名冲突/跨表SN唯一/计算量引用规则"));

        // 同一 IEC 104 采集口下不同 COMMADDR 的多台通管机逻辑装置共用端口级 IP:PORT 不误报 DB.UNIT_NET，
        // 而不同采集口争抢同一 IP:PORT 时准确命中 DB.UNIT_NET。
        StudioStore gwStore;
        QString gwErr;
        const auto addGw = [&gwStore, &gwErr](const char *table,
                                              const QHash<QString, QString> &vals) {
            const QString t = QLatin1String(table);
            const TableDef *def = findTable(t);
            RecordRow row = gwStore.blankRow(t);
            for (QHash<QString, QString>::const_iterator it = vals.constBegin();
                 it != vals.constEnd(); ++it) {
                row[def->indexOf(it.key())] = it.value();
            }
            return gwStore.appendFixture(t, row, &gwErr);
        };
        addGw("CFGSITE", {{QStringLiteral("SITEID"), QStringLiteral("1")},
                          {QStringLiteral("SITENAME"), QStringLiteral("通管站")}});
        addGw("CFGBAY", {{QStringLiteral("BAYID"), QStringLiteral("1")},
                         {QStringLiteral("BAYNAME"), QStringLiteral("间隔1")},
                         {QStringLiteral("SITEID"), QStringLiteral("1")}});
        addGw("CFGUNITMODEL", {{QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                               {QStringLiteral("UNITMODELNAME"), QStringLiteral("M104")},
                               {QStringLiteral("UNITTYPE"), QStringLiteral("1")}});
        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("1")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("测控1")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("1")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("1")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("2")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("测控2")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("1")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("2")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        const QVector<ValidationIssue> gwOkIssues = validateDatabaseConfig(&gwStore);
        bool gwFalseNetErr = false;
        for (int i = 0; i < gwOkIssues.size(); ++i) {
            if (gwOkIssues.at(i).ruleId == QLatin1String("DB.UNIT_NET")) {
                gwFalseNetErr = true;
            }
        }
        expect(!gwFalseNetErr,
               QStringLiteral("同采集口不同通讯地址的多台 IEC 104 装置共用通管机 IP:PORT 不误报地址冲突"));

        addGw("RTUNITINFO", {{QStringLiteral("UNITID"), QStringLiteral("3")},
                             {QStringLiteral("UNITNAME"), QStringLiteral("跨口冲突测控")},
                             {QStringLiteral("SITEID"), QStringLiteral("1")},
                             {QStringLiteral("BAYID"), QStringLiteral("1")},
                             {QStringLiteral("UNITMODELID"), QStringLiteral("1")},
                             {QStringLiteral("NODEALIAID"), QStringLiteral("10")},
                             {QStringLiteral("PORTLOGICID"), QStringLiteral("2")},
                             {QStringLiteral("PROTOCOL"), QStringLiteral("104")},
                             {QStringLiteral("COMMADDR"), QStringLiteral("1")},
                             {QStringLiteral("IPA"), QStringLiteral("127.0.0.1")},
                             {QStringLiteral("PORTA"), QStringLiteral("2404")}});
        const QVector<ValidationIssue> gwConflictIssues = validateDatabaseConfig(&gwStore);
        bool gwCaughtCrossPort = false;
        for (int i = 0; i < gwConflictIssues.size(); ++i) {
            if (gwConflictIssues.at(i).ruleId == QLatin1String("DB.UNIT_NET")) {
                gwCaughtCrossPort = true;
            }
        }
        expect(gwCaughtCrossPort,
               QStringLiteral("不同采集口争抢同一对端 IP:PORT 时命中 DB.UNIT_NET 冲突"));
    }

    // 4) 外框检查全覆盖：单页检查（总览页/二次设备页/通讯节点页/报表页）、未保存业务规则实时检出、
    //    隐藏的信息输出自动弹出、六大分区全库检查以及一键自动修复。
    const QStringList singleCheckKeys = QStringList()
                                        << QStringLiteral("db.network")
                                        << QStringLiteral("db.units:1")
                                        << QStringLiteral("comm.node:10")
                                        << QStringLiteral("report:builtin:1");
    for (int i = 0; i < singleCheckKeys.size(); ++i) {
        ConfigPage *pg = window->openPage(singleCheckKeys.at(i));
        const int beforeOne = app->context()->messages()->rowCount();
        window->checkCurrent();
        expect(pg != nullptr && app->context()->messages()->rowCount() > beforeOne,
               QStringLiteral("单页检查实际输出消息：") + singleCheckKeys.at(i));
    }

    // 端口详情页未保存非法 IPv4 时点工具栏「检查当前页」，不再假通过，而是通过内存快照触发业务规则报错。
    if (RecordPage *ethPort =
            qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:2")))) {
        RecordBuffer *pBuf = ethPort->forms().first()->buffer();
        const int ipCol = pBuf->definition()->indexOf(QStringLiteral("PARANETADDR"));
        if (ipCol >= 0 && pBuf->count() > 0) {
            ethPort->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, ipCol, QStringLiteral("999.1.1.1")));
            const int beforePortCheck = app->context()->messages()->rowCount();
            window->checkCurrent();
            bool caughtIpError = false;
            for (int r = beforePortCheck; r < app->context()->messages()->rowCount(); ++r) {
                if (app->context()->messages()->entry(r).level == MessageLevel::Error &&
                    app->context()->messages()->entry(r).text.contains(QStringLiteral("999.1.1.1"))) {
                    caughtIpError = true;
                }
            }
            expect(caughtIpError,
                   QStringLiteral("通讯端口页未保存非法 IP 时「检查当前页」触发业务规则报错"));
            ethPort->undoStack()->undo();
        }
    }

    // 顺控票详情页未保存悬空控制目标时，「检查当前页」与「全库检查」均能检出未保存错误；同时自动弹出被关闭的信息输出栏。
    QDockWidget *logDock = window->findChild<QDockWidget *>(QStringLiteral("dock.messages"));
    if (RecordPage *seqTicket =
            qobject_cast<RecordPage *>(window->openPage(QStringLiteral("seq.ticket:1")))) {
        RecordBuffer *itemBuf = seqTicket->grids().first()->buffer();
        const int devCol = itemBuf->definition()->indexOf(QStringLiteral("DEVICEID"));
        if (devCol >= 0 && itemBuf->count() > 0) {
            seqTicket->undoStack()->push(
                RecordBuffer::makeSetCell(itemBuf, 0, devCol, QStringLiteral("999999")));
            const int beforeSeqCheck = app->context()->messages()->rowCount();
            window->checkCurrent();
            bool caughtSeqSingle = false;
            for (int r = beforeSeqCheck; r < app->context()->messages()->rowCount(); ++r) {
                if (app->context()->messages()->entry(r).level == MessageLevel::Error &&
                    app->context()->messages()->entry(r).text.contains(QStringLiteral("999999"))) {
                    caughtSeqSingle = true;
                }
            }
            expect(caughtSeqSingle,
                   QStringLiteral("顺控票页未保存悬空目标时「检查当前页」检出错误"));

            if (logDock != nullptr) {
                logDock->hide();
            }
            const int beforeProjDirty = app->context()->messages()->rowCount();
            window->checkProject();
            bool caughtSeqProj = false;
            QSet<QString> seenModules;
            for (int r = beforeProjDirty; r < app->context()->messages()->rowCount(); ++r) {
                const MessageEntry &ent = app->context()->messages()->entry(r);
                seenModules.insert(ent.module);
                if (ent.level == MessageLevel::Error &&
                    ent.text.contains(QStringLiteral("999999"))) {
                    caughtSeqProj = true;
                }
            }
            expect(caughtSeqProj && (logDock == nullptr || logDock->isVisible()),
                   QStringLiteral("全库检查合并打开页未保存改动并自动重新弹出信息输出停靠窗"));
            expect(seenModules.size() >= 6,
                   QStringLiteral("全库检查覆盖数据库、图形、报表、通讯、程序化操作与 AGVC 六大分区"));
            seqTicket->undoStack()->undo();
        }
    }

    const int beforeLogs = app->context()->messages()->rowCount();
    window->checkProject();
    expect(app->context()->messages()->rowCount() > beforeLogs,
           QStringLiteral("P0-6：StudioWindow::checkProject 触发全工程静态校验并输出消息"));
    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList(), QString());
    settle();
    expect(window->repairProject(),
           QStringLiteral("StudioWindow::repairProject 执行数据库与通讯自动修复成功"));
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
