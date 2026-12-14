#include "studio_check_harness.h"

#include "arp/commcfg/register_studio.h"
#include "arp/studio/config_page.h"
#include "arp/studio/modbus_rule_editor.h"
#include "arp/studio/navigator_tree.h"
#include "arp/studio/param_form.h"
#include "arp/studio/record_buffer.h"
#include "arp/studio/record_grid.h"
#include "arp/studio/record_page.h"
#include "arp/studio/schema.h"
#include "arp/studio/studio_app.h"
#include "arp/studio/studio_store.h"
#include "arp/studio/studio_window.h"
#include "database_pages.h"

#include <QAction>
#include <QComboBox>
#include <QLineEdit>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUndoStack>

namespace arp {
namespace studio {
namespace check_detail {

/*
 * 网络配置与通讯节点的分工（用户
 * 2026-11-25）：网络配置列全部站控层设备；通讯组态只列通讯类节点，主备前置按
 * 逻辑号合成一项；通讯节点页不含 RTNODEINFO
 * 的参数表单、没有含糊的「主机」页签；主机转发页叫「主机转发」；通讯树上的端口写
 * COM、ETH，不重复名字；最后一台、还挂着通讯配置的通讯节点不能删，同逻辑号下的备机能删。
 */
void checkNetworkAndCommNodes(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    ConfigPage *netPage = window->openPage(QStringLiteral("db.network"));
    QTableView *netView = netPage != nullptr
                              ? netPage->findChild<QTableView *>(QStringLiteral("grid.RTNODEINFO"))
                              : nullptr;
    expect(netView != nullptr &&
               netView->model()->rowCount() == store->rowCount(QStringLiteral("RTNODEINFO")) &&
               store->rowCount(QStringLiteral("RTNODEINFO")) == 5,
           QStringLiteral("网络配置列出全部站控层设备（两台服务器、操作员站、两台前置）"));

    NavigatorTree *nav = window->findChild<NavigatorTree *>(QStringLiteral("nav.comm"));
    QTreeWidgetItem *root = nav != nullptr ? nav->tree()->topLevelItem(0) : nullptr;
    expect(root != nullptr && root->childCount() == 1 &&
               NavigatorTree::pageKeyOf(root->child(0)) == QLatin1String("comm.node:10") &&
               root->child(0)->text(0) == QStringLiteral("示例前置"),
           QStringLiteral("通讯组态只列通讯类节点，主备前置按逻辑号 10 合成「示例前置」一项"));
    QStringList portTexts;
    if (root != nullptr && root->childCount() > 0) {
        QTreeWidgetItemIterator it(root->child(0));
        for (; *it != nullptr; ++it) {
            if (NavigatorTree::pageKeyOf(*it).startsWith(QLatin1String("comm.port:"))) {
                portTexts.append((*it)->text(0));
            }
        }
    }
    expect(portTexts.size() == 3 && portTexts.at(0) == QStringLiteral("COM1 · IEC 103 · 采集") &&
               portTexts.at(1) == QStringLiteral("ETH2 · IEC 104 · 采集") &&
               portTexts.at(2) == QStringLiteral("ETH3 · IEC 104 · 监控"),
           QStringLiteral("通讯树上的端口写 COM1、ETH2、ETH3，不重复名字：") +
               portTexts.join(QStringLiteral(" | ")));

    ConfigPage *nodePage = window->openPage(QStringLiteral("comm.node:10"));
    QTabWidget *tabs = nodePage != nullptr
                           ? nodePage->findChild<QTabWidget *>(QStringLiteral("comm.node.tabs"))
                           : nullptr;
    QStringList tabTitles;
    for (int i = 0; tabs != nullptr && i < tabs->count(); ++i) {
        tabTitles.append(tabs->tabText(i));
    }
    expect(
        nodePage != nullptr && qobject_cast<RecordPage *>(nodePage) == nullptr &&
            nodePage->findChildren<ParamForm *>().isEmpty() &&
            tabTitles == words("关联主机 通讯板卡 对下采集口 对上监控口 对上调度转发 对上主机转发"),
        QStringLiteral("通讯节点页不改站控层设备，只列对上对下的规约配置：") +
            tabTitles.join(QLatin1Char(' ')));
    QTableView *machines =
        nodePage != nullptr
            ? nodePage->findChild<QTableView *>(QStringLiteral("comm.node.machines"))
            : nullptr;
    QTableView *acquisition =
        nodePage != nullptr
            ? nodePage->findChild<QTableView *>(QStringLiteral("comm.node.acquisition"))
            : nullptr;
    expect(machines != nullptr && machines->model()->rowCount() == 2 && acquisition != nullptr &&
               acquisition->model()->rowCount() == 2 &&
               acquisition->model()->index(0, 1).data().toString() == QStringLiteral("COM"),
           QStringLiteral("通讯节点页列出两台关联主机和两个对下采集口（类型写 COM）"));
    expect(window->openPage(QStringLiteral("comm.node:1")) == nullptr,
           QStringLiteral("服务器的逻辑号打不开通讯节点页（不做兼容兜底）"));

    ConfigPage *hostPage = window->openPage(QStringLiteral("comm.host:1"));
    expect(hostPage != nullptr && hostPage->pageTitle().startsWith(QStringLiteral("主机转发 ")),
           QStringLiteral("CFGHOST 的页叫「主机转发」"));

    expect(stationDeviceRemovalBlocker(store, QStringLiteral("5")).isEmpty(),
           QStringLiteral("同一逻辑号下还有主机时，可以删备用前置"));
    RecordRow lone = store->row(QStringLiteral("RTNODEINFO"),
                                store->findRow(QStringLiteral("RTNODEINFO"),
                                               QStringLiteral("NODEID"), QStringLiteral("4")));
    expect(stationDeviceRemovalBlocker(store, QStringLiteral("1")).isEmpty(),
           QStringLiteral("没有通讯配置的服务器可以删"));
    QString error;
    store->removeRow(
        QStringLiteral("RTNODEINFO"),
        store->findRow(QStringLiteral("RTNODEINFO"), QStringLiteral("NODEID"), QStringLiteral("5")),
        &error);
    const QString blocker = stationDeviceRemovalBlocker(store, QStringLiteral("4"));
    expect(blocker.contains(QStringLiteral("最后一台")) &&
               blocker.contains(QStringLiteral("通讯板卡")),
           QStringLiteral("最后一台、还挂着通讯配置的通讯节点不能删：") + blocker);
    RecordRow backup = lone;
    const TableDef *nodeDef = findTable(QStringLiteral("RTNODEINFO"));
    backup[nodeDef->indexOf(QStringLiteral("NODEID"))] = QStringLiteral("5");
    backup[nodeDef->indexOf(QStringLiteral("NODENAME"))] = QStringLiteral("示例前置 2");
    backup[nodeDef->indexOf(QStringLiteral("HOSTSLAVEPROP"))] = QStringLiteral("0");
    expect(store->insertRow(QStringLiteral("RTNODEINFO"), backup, &error),
           QStringLiteral("放回备用前置：") + error);

    // 采集口页面带「挂入装置…」「从本口卸下」按钮；监控口不带装置挂载按钮。
    ConfigPage *acqPortPage = window->openPage(QStringLiteral("comm.port:1"));
    ConfigPage *monPortPage = window->openPage(QStringLiteral("comm.port:3"));
    expect(acqPortPage != nullptr &&
               acqPortPage->findChild<QAction *>(QStringLiteral("comm.port.mountUnits")) != nullptr &&
               acqPortPage->findChild<QAction *>(QStringLiteral("comm.port.unmountUnits")) != nullptr,
           QStringLiteral("采集口页提供挂入与卸下装置操作"));
    expect(monPortPage != nullptr &&
               monPortPage->findChild<QAction *>(QStringLiteral("comm.port.mountUnits")) == nullptr,
           QStringLiteral("监控口页不提供装置挂载操作"));

    // 装置参数页改选挂载采集端口保存时，自动联动板内端口序号并写库。
    ConfigPage *unit1Page = window->openPage(QStringLiteral("db.unit:1"));
    ParamForm *unitForm =
        unit1Page != nullptr ? unit1Page->findChild<ParamForm *>() : nullptr;
    expect(unitForm != nullptr && unitForm->focusColumn(QStringLiteral("PORTLOGICID")),
           QStringLiteral("装置参数页提供挂载采集端口字段"));
    if (unitForm != nullptr && unitForm->focusColumn(QStringLiteral("PORTLOGICID"))) {
        const QModelIndex valIdx = unitForm->view()->model()->index(
            unitForm->view()->currentIndex().row(), 1);
        unitForm->view()->model()->setData(valIdx, QStringLiteral("2"), Qt::EditRole);
        QString saveErr;
        expect(unit1Page->save(&saveErr), QStringLiteral("装置改挂采集口保存成功：") + saveErr);
        const int uRow = firstRowWhere(store, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"),
                                       QStringLiteral("1"));
        expect(uRow >= 0 &&
                   store->cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("PORTLOGICID")) ==
                       QLatin1String("2") &&
                   store->cell(QStringLiteral("RTUNITINFO"), uRow, QStringLiteral("MAINPORTINSECTID")) ==
                       QLatin1String("2"),
               QStringLiteral("装置参数页改选采集端口后同步更新 PORTLOGICID 与 MAINPORTINSECTID"));
        unitForm->view()->model()->setData(valIdx, QStringLiteral("1"), Qt::EditRole);
        expect(unit1Page->save(&saveErr), QStringLiteral("恢复装置 1 挂载到 COM1：") + saveErr);
    }

    window->setCloseAnswer(CloseAnswer::Discard);
    window->closePages(QStringList()
                           << QStringLiteral("db.network") << QStringLiteral("comm.node:10")
                           << QStringLiteral("comm.host:1") << QStringLiteral("comm.port:1")
                           << QStringLiteral("comm.port:3") << QStringLiteral("db.unit:1"),
                       QString());
    settle();
}


void checkCommUndoAndLegacyMount(StudioApp *app, StudioWindow *window) {
    StudioStore *store = app->store();
    const QString portsTable = QStringLiteral("CFGCOMMPORT");
    QString portId;
    int portRow = -1;
    for (int r = 0; r < store->rowCount(portsTable); ++r) {
        if (store->cell(portsTable, r, QStringLiteral("PORTUSAGE")) != QLatin1String("0") &&
            !store->cell(portsTable, r, QStringLiteral("SECTID")).trimmed().isEmpty()) {
            portRow = r;
            portId = store->primaryKeyOf(portsTable, r);
            break;
        }
    }
    expect(portRow >= 0 && !portId.isEmpty(), QStringLiteral("示例库里有板卡上的采集口"));
    if (portRow < 0) {
        return;
    }

    // 1. 老库挂接规则：PORTLOGICID 为空，只按 (NODEALIAID, SECTID, MAINPORTINSECTID) 挂接的装置应显示在端口页里。
    const QString unitsTable = QStringLiteral("RTUNITINFO");
    const TableDef *unitDef = findTable(unitsTable);
    expect(unitDef != nullptr, QStringLiteral("有 RTUNITINFO 表定义"));
    if (unitDef == nullptr) {
        return;
    }
    const QString legacyUnitId = store->suggestId(unitsTable);
    RecordRow legacyRow = store->blankRow(unitsTable);
    legacyRow[unitDef->indexOf(QStringLiteral("UNITID"))] = legacyUnitId;
    legacyRow[unitDef->indexOf(QStringLiteral("UNITNAME"))] = QStringLiteral("老库挂接装置");
    legacyRow[unitDef->indexOf(QStringLiteral("PORTLOGICID"))] = QString();
    legacyRow[unitDef->indexOf(QStringLiteral("NODEALIAID"))] =
        store->cell(portsTable, portRow, QStringLiteral("NODEALIAID"));
    legacyRow[unitDef->indexOf(QStringLiteral("SECTID"))] =
        store->cell(portsTable, portRow, QStringLiteral("SECTID"));
    legacyRow[unitDef->indexOf(QStringLiteral("MAINPORTINSECTID"))] =
        store->cell(portsTable, portRow, QStringLiteral("PORTINSECTID"));
    legacyRow[unitDef->indexOf(QStringLiteral("SITEID"))] =
        store->cell(portsTable, portRow, QStringLiteral("SITEID"));
    QString error;
    expect(store->insertRow(unitsTable, legacyRow, &error),
           QStringLiteral("插入老库挂接装置：") + error);

    RecordPage *portPage =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:") + portId));
    expect(portPage != nullptr && !portPage->grids().isEmpty(), QStringLiteral("打开采集端口页"));
    if (portPage != nullptr && !portPage->grids().isEmpty()) {
        RecordGrid *unitGrid = portPage->grids().first();
        expect(unitGrid->buffer()->table() == unitsTable &&
                   unitGrid->buffer()->findKey(legacyUnitId) >= 0,
               QStringLiteral("端口页装置表显示按 (NODEALIAID, SECTID, MAINPORTINSECTID) 挂接的老库装置"));

        // 2. 规约参数严格按实际规约展示：COM1（IEC 103）只展示 IEC 103 轮询/调度参数，不出现 IEC 104 或 Modbus 项，
        //    且装置工具栏隐藏 Modbus「规约解析配置…」动作。
        QLineEdit *respEdit =
            portPage->findChild<QLineEdit *>(QStringLiteral("comm.param.RESPONSETIMEOUT"));
        QAction *com1ModbusAct =
            portPage->recordToolBar() != nullptr
                ? portPage->recordToolBar()->findChild<QAction *>(
                      QStringLiteral("comm.port.unitModbusRules"))
                : nullptr;
        expect(respEdit != nullptr && respEdit->isEnabled() &&
                   portPage->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                       nullptr &&
                   portPage->findChild<QComboBox *>(
                       QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
                   com1ModbusAct != nullptr && !com1ModbusAct->isVisible(),
               QStringLiteral("IEC 103 端口只显示 IEC 103 规约参数且隐藏 Modbus 解析入口"));

        // 通讯组态撤销栈接入外框「编辑 → 撤销/重做」：在规约参数页签修改后直接经外框撤销、重做。
        if (respEdit != nullptr) {
            const QString oldText = respEdit->text();
            const QString oldResInfo = store->cell(portsTable, portRow, QStringLiteral("RESINFO"));
            respEdit->setText(QStringLiteral("1500"));
            emit respEdit->editingFinished();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO"))
                       .contains(QStringLiteral("RESPONSETIMEOUT=1500")) &&
                       window->undoAction()->isEnabled(),
                   QStringLiteral("修改规约参数后外框「撤销」可用"));
            window->undoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO")) == oldResInfo &&
                       respEdit->text() == oldText,
                   QStringLiteral("外框「撤销」撤回通讯组态规约参数修改"));
            window->redoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO"))
                       .contains(QStringLiteral("RESPONSETIMEOUT=1500")) &&
                       respEdit->text() == QStringLiteral("1500"),
                   QStringLiteral("外框「重做」恢复通讯组态规约参数修改"));
            window->undoAction()->trigger();
            settle();
            expect(store->cell(portsTable, portRow, QStringLiteral("RESINFO")) == oldResInfo &&
                       window->redoAction()->isEnabled(),
                   QStringLiteral("再次撤销后恢复原值且可重做"));
        }
    }

    // 3. ETH2（IEC 104 采集口）与 ETH3（IEC 104 监控口）各显示对应方向的 IEC 104 参数，并在切换规约时动态切换面板。
    RecordPage *iec104Acq =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:2")));
    RecordPage *iec104Mon =
        qobject_cast<RecordPage *>(window->openPage(QStringLiteral("comm.port:3")));
    QComboBox *isoCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.ISOLATION"))
            : nullptr;
    QComboBox *timeCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.CP56TIMEBASE"))
            : nullptr;
    QComboBox *spTypeCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.SETPOINTTYPE"))
            : nullptr;
    QComboBox *spSboCombo =
        iec104Acq != nullptr
            ? iec104Acq->findChild<QComboBox *>(QStringLiteral("comm.param.SETPOINTSBO"))
            : nullptr;
    expect(iec104Acq != nullptr && isoCombo != nullptr && timeCombo != nullptr &&
               spTypeCombo != nullptr && spSboCombo != nullptr &&
               iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) !=
                   nullptr &&
               iec104Acq->findChild<QComboBox *>(
                   QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
               iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.YXADDRBASE")) ==
                   nullptr,
           QStringLiteral("IEC 104 采集口隔离方式与时标基准均改为下拉框且只显示采集参数"));
    expect(iec104Mon != nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.ISOLATION")) !=
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.CP56TIMEBASE")) !=
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.SBFLAG")) != nullptr &&
               iec104Mon->findChild<QComboBox *>(QStringLiteral("comm.param.REQUIRESWITCHSBO")) !=
                   nullptr &&
               iec104Mon->findChild<QLineEdit *>(QStringLiteral("comm.param.YXADDRBASE")) !=
                   nullptr &&
               iec104Mon->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                   nullptr &&
               iec104Mon->findChild<QComboBox *>(
                   QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr,
           QStringLiteral("IEC 104 监控口隔离方式、时标基准、置数透传与遥控先选后执均改为下拉框"));
    if (isoCombo != nullptr && timeCombo != nullptr) {
        const int port2Row = store->findRow(portsTable, QStringLiteral("PORTID"), QStringLiteral("2"));
        const QString oldRes2 = store->cell(portsTable, port2Row, QStringLiteral("RESINFO"));
        const int fwdIdx = isoCombo->findData(QStringLiteral("FORWARD"));
        const int locIdx = timeCombo->findData(QStringLiteral("LOCAL"));
        expect(fwdIdx >= 0 && locIdx >= 0, QStringLiteral("隔离与时标下拉包含 FORWARD 与 LOCAL 选项"));
        isoCombo->setCurrentIndex(fwdIdx);
        timeCombo->setCurrentIndex(locIdx);
        settle();
        const QString updatedRes2 = store->cell(portsTable, port2Row, QStringLiteral("RESINFO"));
        expect(updatedRes2.contains(QStringLiteral("ISOLATION=FORWARD")) &&
                   updatedRes2.contains(QStringLiteral("CP56TIMEBASE=LOCAL")),
               QStringLiteral("选择隔离与时标下拉项自动写回 RESINFO"));
        window->undoAction()->trigger();
        window->undoAction()->trigger();
        settle();
        expect(store->cell(portsTable, port2Row, QStringLiteral("RESINFO")) == oldRes2,
               QStringLiteral("外框撤销可回退隔离与时标下拉修改"));
    }
    if (iec104Acq != nullptr && !iec104Acq->forms().isEmpty()) {
        RecordBuffer *pBuf = iec104Acq->forms().first()->buffer();
        const int pCol = pBuf->definition()->indexOf(QStringLiteral("PORTPROTOCOLID"));
        QAction *eth2ModbusAct =
            iec104Acq->recordToolBar() != nullptr
                ? iec104Acq->recordToolBar()->findChild<QAction *>(
                      QStringLiteral("comm.port.unitModbusRules"))
                : nullptr;
        if (pCol >= 0 && pBuf->count() > 0) {
            // 切换为 Modbus TCP（PROTOCOLID = 4）-> 立即切换为 Modbus 参数（字节序/类型/功能码/块读均为下拉）并显示「规约解析配置…」
            iec104Acq->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, pCol, QStringLiteral("4")));
            settle();
            expect(iec104Acq->findChild<QComboBox *>(
                       QStringLiteral("comm.param.MODBUSBYTEORDER")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSAITYPE")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSDIFC")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSAIFC")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSBLOCKREAD")) != nullptr &&
                       iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.GIPERIOD")) ==
                           nullptr &&
                       eth2ModbusAct != nullptr && eth2ModbusAct->isVisible(),
                   QStringLiteral("端口规约切为 Modbus 时动态切换 Modbus 下拉参数并显示规约解析配置入口"));

            // 切换为 IEC 61850（PROTOCOLID = 61850）-> 立即切换为 61850 MMS 参数并隐藏 Modbus 解析入口
            iec104Acq->undoStack()->push(
                RecordBuffer::makeSetCell(pBuf, 0, pCol, QStringLiteral("61850")));
            settle();
            expect(iec104Acq->findChild<QLineEdit *>(QStringLiteral("comm.param.ARCBNO")) !=
                       nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.AWAITCMDTERM")) != nullptr &&
                       iec104Acq->findChild<QComboBox *>(
                           QStringLiteral("comm.param.MODBUSBYTEORDER")) == nullptr &&
                       eth2ModbusAct != nullptr && !eth2ModbusAct->isVisible(),
                   QStringLiteral("端口规约切为 IEC 61850 时动态切换 MMS 参数并隐藏 Modbus 解析入口"));

            iec104Acq->undoStack()->undo();
            iec104Acq->undoStack()->undo();
            settle();
        }
    }
    window->closePages(
        QStringList() << QStringLiteral("comm.port:2") << QStringLiteral("comm.port:3"), QString());
    settle();

    const int insertedRow = store->findRow(unitsTable, QStringLiteral("UNITID"), legacyUnitId);
    if (insertedRow >= 0) {
        store->removeRow(unitsTable, insertedRow, &error);
    }
}


}  // namespace check_detail
}  // namespace studio
}  // namespace arp
