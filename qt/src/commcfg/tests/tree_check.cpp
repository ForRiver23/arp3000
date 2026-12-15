// arp_commcfg_tree_check：通讯组态树的数据操作自检。
// 临时 SQLite 库执行建库脚本和合成夹具（tests/tree_fixture.sql），经 StudioStore 接库，用
// CommTreeEditor：
//   0. 通讯节点只列通讯类节点（前置机），服务器、客户端不进通讯组态；
//   1. 新建板卡：板卡行的各列，按型号生成的两个缺省端口（只取本型号的）及其照抄的参数；
//   2. 增加 COM、ETH、CAN（板内序号接着编、缺省名 COM3 这样、缺省参数）、删除端口；
//   3. 挂装置：装置的 PORTLOGICID、NODEALIAID、SECTID、MAINPORTINSECTID
//   等于端口的；装置挂不到监控口；
//   4. 挂调度通道：调度的 NODEALIAID、SECTALIAID、SLAVEPORTINSECTID，端口用途改成监控；
//   5. 规约参数写进端口的保留信息列：原有的其他内容原样保留，同一个键原地替换，超过 480 字节拒绝；
//   6. 删除挂着装置的端口：装置留下、挂接列清空；
//   7. 全部撤销后与夹具一致。
// 每一步都从库里重读后核对（不是只看缓存）。全部通过返回 0。

#include "arp/commcfg/comm_tree_editor.h"
#include "arp/commcfg/comm_validator.h"

#include "arp/config/comm_mount.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/studio/seq_in_node.h"
#include "arp/studio/studio_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QUndoStack>

#include <cstddef>
#include <cstdio>
#include <string>
#include <vector>

namespace {

using arp::commcfg::CommTreeEditor;
using arp::studio::StudioStore;

const char kProgram[] = "arp_commcfg_tree_check";
int g_fails = 0;

void fail(int line, const char *text) {
    std::fprintf(stderr, "%s: tree_check.cpp:%d: %s\n", kProgram, line, text);
    ++g_fails;
}

#define CHECK(cond)                \
    do {                           \
        if (!(cond)) {             \
            fail(__LINE__, #cond); \
        }                          \
    } while (0)

// 从库里重读后取一格。
QString dbCell(StudioStore *store, const QString &table, const QString &keyColumn, const QString &key,
               const char *column) {
    QString error;
    store->reload(&error);
    const int row = store->findRow(table, keyColumn, key);
    return row < 0 ? QStringLiteral("<无此行>") : store->cell(table, row, QLatin1String(column));
}

bool openStore(const QString &dir, StudioStore *store) {
    const QString ini = QDir(dir).filePath(QStringLiteral("tree_db.ini"));
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(QStringLiteral(ARP_COMMCFG_DB_DRIVER), QDir(dir).filePath(QStringLiteral("tree.db")))
                   .toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(ini, &error) || !db.open(&error)
        || !db.execScript(QStringLiteral(ARP_COMMCFG_DB_SCHEMA), &statements, &error)
        || !db.execScript(QStringLiteral(ARP_COMMCFG_DB_FIXTURE), &statements, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    db.close();
    if (!store->connectDb(ini, &error)) {
        std::fprintf(stderr, "%s: %s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    return true;
}

QString port(StudioStore *s, const QString &id, const char *column) {
    return dbCell(s, QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), id, column);
}

QString unit(StudioStore *s, const QString &id, const char *column) {
    return dbCell(s, QStringLiteral("RTUNITINFO"), QStringLiteral("UNITID"), id, column);
}

QString board(StudioStore *s, const QString &id, const char *column) {
    return dbCell(s, QStringLiteral("CFGSECTION"), QStringLiteral("SECTID"), id, column);
}

QString dispatch(StudioStore *s, const QString &id, const char *column) {
    return dbCell(s, QStringLiteral("CFGDIAODU"), QStringLiteral("DIAODUID"), id, column);
}

void checkNodes(CommTreeEditor *editor) {
    CHECK(editor->nodeAliases() == QStringList() << QStringLiteral("1"));
    CHECK(editor->machinesOfNode(QStringLiteral("1")) == QStringList() << QStringLiteral("1"));
    CHECK(editor->machinesOfNode(QStringLiteral("2")).isEmpty());
}

void checkBoard(StudioStore *s, CommTreeEditor *editor, QString *sectId, QStringList *ports) {
    QString error;
    *sectId = editor->addBoard(QStringLiteral("1"), QStringLiteral("1"), &error);
    CHECK(!sectId->isEmpty());
    CHECK(board(s, *sectId, "SECTMODELID") == QLatin1String("1"));
    CHECK(board(s, *sectId, "SECTTYPE") == QLatin1String("7"));
    CHECK(board(s, *sectId, "NODEALIAID") == QLatin1String("1"));
    CHECK(board(s, *sectId, "SITEID") == QLatin1String("1"));
    CHECK(board(s, *sectId, "SEQINNODE") == QLatin1String("1"));
    CHECK(!board(s, *sectId, "SECTALIAID").isEmpty());
    *ports = editor->portsOfBoard(*sectId);
    CHECK(ports->size() == 2);
    if (ports->size() != 2) {
        return;
    }
    const QString serial = ports->at(0);
    const QString net = ports->at(1);
    CHECK(port(s, serial, "PORTINSECTID") == QLatin1String("1") &&
          port(s, serial, "PORTTYPE") == QLatin1String("2"));
    CHECK(port(s, serial, "PORTNAME") == QStringLiteral("COM1") &&
          port(s, serial, "PORTPROTOCOLID") == QLatin1String("103"));
    CHECK(port(s, net, "PORTNAME") == QStringLiteral("ETH2"));
    CHECK(editor->portsOfNode(QStringLiteral("1")) == *ports);
    CHECK(port(s, serial, "PARAASYNBAUD") == QLatin1String("19200") &&
          port(s, serial, "PARAASYNSTOPBIT") == QLatin1String("0") &&
          port(s, serial, "PARAASYNCHECKBIT") == QLatin1String("2"));
    CHECK(port(s, serial, "SECTID") == *sectId && port(s, serial, "NODEALIAID") == QLatin1String("1"));
    CHECK(port(s, serial, "PORTUSAGE") == QLatin1String("1") &&
          port(s, serial, "IFOPENED") == QLatin1String("1"));
    CHECK(port(s, net, "PORTINSECTID") == QLatin1String("2") &&
          port(s, net, "PORTTYPE") == QLatin1String("6"));
    CHECK(port(s, net, "PARANETPORT") == QLatin1String("2404") && port(s, net, "PORTPROTOCOLID") == QLatin1String("104"));
    CHECK(port(s, serial, "PORTLOGICID") != port(s, net, "PORTLOGICID"));
}

void checkAddRemovePort(StudioStore *s, CommTreeEditor *editor, const QString &sectId) {
    QString error;
    const QString added = editor->addPort(sectId, arp::commcfg::PortKind::Serial, &error);
    CHECK(!added.isEmpty());
    CHECK(port(s, added, "PORTINSECTID") == QLatin1String("3") &&
          port(s, added, "PORTTYPE") == QLatin1String("2"));
    CHECK(port(s, added, "PARAASYNBAUD") == QLatin1String("9600") &&
          port(s, added, "PARAASYNSTOPBIT") == QLatin1String("0") &&
          port(s, added, "PARAASYNCHECKBIT") == QLatin1String("0"));
    CHECK(port(s, added, "PORTNAME") == QStringLiteral("COM3"));
    CHECK(editor->removePort(added, &error));
    CHECK(port(s, added, "PORTID") == QStringLiteral("<无此行>"));
    const QString eth = editor->addPort(sectId, arp::commcfg::PortKind::Network, &error);
    const QString can = editor->addPort(sectId, arp::commcfg::PortKind::Can, &error);
    CHECK(port(s, eth, "PORTNAME") == QStringLiteral("ETH3") &&
          port(s, eth, "PORTTYPE") == QLatin1String("6"));
    CHECK(port(s, can, "PORTNAME") == QStringLiteral("CAN4") &&
          port(s, can, "PORTTYPE") == QLatin1String("1") &&
          port(s, can, "PARACANSPEED") == QLatin1String("250"));
    CHECK(editor->removePort(can, &error) && editor->removePort(eth, &error));
}

void checkMounts(StudioStore *s, CommTreeEditor *editor, const QString &sectId, const QStringList &ports) {
    QString error;
    const QString serial = ports.at(0);
    const QString net = ports.at(1);
    CHECK(editor->mountUnit(QStringLiteral("1"), serial, &error));
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID") == port(s, serial, "PORTLOGICID"));
    CHECK(unit(s, QStringLiteral("1"), "SECTID") == sectId);
    CHECK(unit(s, QStringLiteral("1"), "MAINPORTINSECTID") == QLatin1String("1"));
    CHECK(unit(s, QStringLiteral("1"), "NODEALIAID") == QLatin1String("1"));
    CHECK(unit(s, QStringLiteral("1"), "PROTOCOL") == port(s, serial, "PORTPROTOCOLID"));
    CHECK(unit(s, QStringLiteral("1"), "COMMADDR") == QLatin1String("1"));
    CHECK(editor->acquisitionPorts().contains(serial));
    CHECK(editor->suggestCommAddr(serial) == QLatin1String("2"));
    CHECK(editor->unitsOfPort(serial) == QStringList() << QStringLiteral("1"));
    CHECK(editor->unitsWithoutPort() == QStringList() << QStringLiteral("2"));

    CHECK(editor->mountDispatch(QStringLiteral("1"), net, &error));
    CHECK(dispatch(s, QStringLiteral("1"), "SECTALIAID") == board(s, sectId, "SECTALIAID"));
    CHECK(dispatch(s, QStringLiteral("1"), "SLAVEPORTINSECTID") == QLatin1String("2"));
    CHECK(dispatch(s, QStringLiteral("1"), "NODEALIAID") == QLatin1String("1"));
    CHECK(port(s, net, "PORTUSAGE") == QLatin1String("0"));
    CHECK(editor->dispatchesOfPort(net) == QStringList() << QStringLiteral("1"));
    // 监控口挂不了装置，挂着调度通道的口改不回采集。
    CHECK(!editor->mountUnit(QStringLiteral("2"), net, &error));
    CHECK(!editor->setPortUse(net, arp::commcfg::PortUse::Acquisition, &error));
}

// 采集口批量挂装置（树上「挂装置…」）：一批一条撤销命令；监控口、不存在的端口不收。
void checkMountUnits(StudioStore *s, CommTreeEditor *editor, QUndoStack *undo,
                     const QStringList &ports) {
    QString error;
    const QString serial = ports.at(0);
    const QStringList both = QStringList() << QStringLiteral("1") << QStringLiteral("2");
    CHECK(editor->mountUnits(both, ports.at(1), &error) == -1 && !error.isEmpty());
    CHECK(editor->mountUnits(both, QStringLiteral("9999"), &error) == -1);
    CHECK(editor->mountUnits(QStringList(), serial, &error) == 0);
    CHECK(editor->unmountUnit(QStringLiteral("1"), &error));
    CHECK(editor->unitsWithoutPort() == both);
    const int steps = undo->count();
    CHECK(editor->mountUnits(both, serial, &error) == 2);
    CHECK(undo->count() == steps + 1);
    CHECK(editor->unitsOfPort(serial) == both && editor->unitsWithoutPort().isEmpty());
    CHECK(unit(s, QStringLiteral("2"), "PORTLOGICID") == port(s, serial, "PORTLOGICID"));
    CHECK(unit(s, QStringLiteral("2"), "MAINPORTINSECTID") == QLatin1String("1"));
    // 批量挂入时两台装置均自动分配不冲突的 COMMADDR 且继承端口规约。
    CHECK(unit(s, QStringLiteral("1"), "COMMADDR") == QLatin1String("1"));
    CHECK(unit(s, QStringLiteral("2"), "COMMADDR") == QLatin1String("2"));
    CHECK(unit(s, QStringLiteral("2"), "PROTOCOL") == port(s, serial, "PORTPROTOCOLID"));
    undo->undo();
    CHECK(editor->unitsWithoutPort() == both);
    undo->redo();
    CHECK(editor->unitsOfPort(serial) == both);

    // 装置改挂到另一采集口（含跨节点场景的点表 NODEALIAID 同步与撤销恢复）。
    const QString oldPort = QStringLiteral("50");  // 夹具里挂在节点 1 的采集口
    QHash<QString, QString> ycVals;
    ycVals.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("901"));
    ycVals.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("跨节点测试遥测"));
    ycVals.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    ycVals.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
    ycVals.insert(QStringLiteral("NODEALIAID"), QStringLiteral("99"));
    ycVals.insert(QStringLiteral("UNITID"), QStringLiteral("2"));
    ycVals.insert(QStringLiteral("UNITMODELID"), QStringLiteral("1"));
    ycVals.insert(QStringLiteral("POINTID"), QStringLiteral("1"));
    arp::studio::RecordRow ycRow = s->blankRow(QStringLiteral("RTANALOG"));
    for (QHash<QString, QString>::const_iterator it = ycVals.constBegin(); it != ycVals.constEnd();
         ++it) {
        const int c = s->columnIndex(QStringLiteral("RTANALOG"), it.key());
        if (c >= 0) {
            ycRow[c] = it.value();
        }
    }
    CHECK(s->insertRow(QStringLiteral("RTANALOG"), ycRow, &error));
    CHECK(editor->mountUnit(QStringLiteral("2"), oldPort, &error));
    CHECK(unit(s, QStringLiteral("2"), "PORTLOGICID") == port(s, oldPort, "PORTLOGICID"));
    CHECK(unit(s, QStringLiteral("2"), "NODEALIAID") == port(s, oldPort, "NODEALIAID"));
    CHECK(dbCell(s, QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), QStringLiteral("901"),
                 "NODEALIAID") == port(s, oldPort, "NODEALIAID"));
    undo->undo();
    CHECK(unit(s, QStringLiteral("2"), "PORTLOGICID") == port(s, serial, "PORTLOGICID"));
    CHECK(dbCell(s, QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), QStringLiteral("901"),
                 "NODEALIAID") == QLatin1String("99"));
    const int ycRowIdx =
        s->findRow(QStringLiteral("RTANALOG"), QStringLiteral("YCSIGNALID"), QStringLiteral("901"));
    CHECK(ycRowIdx >= 0 && s->removeRow(QStringLiteral("RTANALOG"), ycRowIdx, &error));
}

void checkResInfo(StudioStore *s, CommTreeEditor *editor) {
    QString error;
    const QString old = QStringLiteral("50");
    CHECK(editor->setProtocolParam(old, QStringLiteral("GIPERIOD"), QStringLiteral("60"), &error));
    CHECK(port(s, old, "RESINFO") == QStringLiteral("VENDOR=abc;自由文字;GIPERIOD=60"));
    CHECK(editor->setProtocolParam(old, QStringLiteral("GIPERIOD"), QStringLiteral("120"), &error));
    CHECK(port(s, old, "RESINFO") == QStringLiteral("VENDOR=abc;自由文字;GIPERIOD=120"));
    CHECK(editor->protocolParam(old, QStringLiteral("GIPERIOD")) == QLatin1String("120"));
    CHECK(!editor->setProtocolParam(old, QStringLiteral("CP56TIMEBASE"), QString(470, QLatin1Char('L')), &error));
    CHECK(!error.isEmpty());
    CHECK(port(s, old, "RESINFO") == QStringLiteral("VENDOR=abc;自由文字;GIPERIOD=120"));
    // 前置读的是同一个列：读出的键值就是写进去的。
    CHECK(arp::config::resInfoValues(port(s, old, "RESINFO")).value(QStringLiteral("GIPERIOD")) == QLatin1String("120"));
}

void checkRemoveMountedPort(StudioStore *s, CommTreeEditor *editor, const QStringList &ports) {
    QString error;
    CHECK(editor->removePort(ports.at(0), &error));
    CHECK(unit(s, QStringLiteral("1"), "UNITNAME") == QStringLiteral("合成装置一"));
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID").isEmpty() && unit(s, QStringLiteral("1"), "SECTID").isEmpty());
    CHECK(editor->unitsWithoutPort().contains(QStringLiteral("1")));
}

void checkUndoAll(StudioStore *s, QUndoStack *undo, const QString &sectId) {
    while (undo->canUndo()) {
        undo->undo();
    }
    CHECK(board(s, sectId, "SECTID") == QStringLiteral("<无此行>"));
    QString error;
    s->reload(&error);
    CHECK(s->rowCount(QStringLiteral("CFGCOMMPORT")) == 1);
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID").isEmpty());
    CHECK(dispatch(s, QStringLiteral("1"), "SLAVEPORTINSECTID").isEmpty());
    CHECK(port(s, QStringLiteral("50"), "RESINFO") == QStringLiteral("VENDOR=abc;自由文字"));
}

// 回归 COMM-05：栈上临时 CommTreeEditor 推入长生命周期 QUndoStack 后立即析构，
// 覆盖栈帧后在 QUndoStack 上执行 undo/redo（含主键冲突、记录缺失等写库失败分支）不得崩溃。
void scrubStackMemory() {
    volatile unsigned char poison[4096];
    for (std::size_t i = 0; i < sizeof(poison); ++i) {
        poison[i] = 0xA5;
    }
}

void pushWithTempEditor(StudioStore *s, QUndoStack *undo, QString *boardId, QString *portId) {
    CommTreeEditor tempEditor(s, undo);
    QString error;
    *boardId = tempEditor.addBoard(QStringLiteral("1"), QStringLiteral("1"), &error);
    CHECK(!boardId->isEmpty());
    *portId = tempEditor.addPort(*boardId, arp::commcfg::PortKind::Serial, &error);
    CHECK(!portId->isEmpty());
    CHECK(tempEditor.setProtocolParam(*portId, QStringLiteral("GIPERIOD"), QStringLiteral("45"),
                                      &error));
    CHECK(tempEditor.mountUnits(QStringList() << QStringLiteral("1"), *portId, &error) == 1);
    CHECK(tempEditor.unmountUnit(QStringLiteral("1"), &error));
    CHECK(tempEditor.removePort(*portId, &error));
}

void checkUndoAfterTempEditorDestroyed(StudioStore *s) {
    QUndoStack undo;
    QString tempBoard;
    QString tempPort;
    pushWithTempEditor(s, &undo, &tempBoard, &tempPort);
    scrubStackMemory();
    CHECK(!tempBoard.isEmpty() && !tempPort.isEmpty());
    if (tempBoard.isEmpty() || tempPort.isEmpty()) {
        return;
    }

    // 1) removePort 的 undo 会重新 insertRow：提前插入同主键行制造写库失败，验证不会写悬空 error。
    QString error;
    arp::studio::RecordRow conflict = s->blankRow(QStringLiteral("CFGCOMMPORT"));
    const int pkCol = s->columnIndex(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"));
    const int logicCol =
        s->columnIndex(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTLOGICID"));
    const int nameCol = s->columnIndex(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTNAME"));
    if (pkCol >= 0) {
        conflict[pkCol] = tempPort;
    }
    if (logicCol >= 0) {
        conflict[logicCol] = QStringLiteral("999");
    }
    if (nameCol >= 0) {
        conflict[nameCol] = QStringLiteral("冲突端口");
    }
    CHECK(s->insertRow(QStringLiteral("CFGCOMMPORT"), conflict, &error));
    undo.undo();  // 主键冲突失败路径
    const int conflictRow =
        s->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), tempPort);
    CHECK(conflictRow >= 0 && s->removeRow(QStringLiteral("CFGCOMMPORT"), conflictRow, &error));

    // 2) removePort 的 redo 遇目标行已不存在（row < 0）失败路径，验证安全跳过。
    undo.redo();

    // 3) 正常 undo 链路（removePort -> unmountUnit -> mountUnits）在临时编辑器析构后仍应生效。
    undo.undo();  // 恢复 tempPort
    CHECK(port(s, tempPort, "PORTID") == tempPort);
    undo.undo();  // 撤销 unmountUnit -> 装置 1 重新挂在 tempPort 上
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID") == port(s, tempPort, "PORTLOGICID"));
    undo.undo();  // 撤销 mountUnits -> 装置 1 恢复未挂接
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID").isEmpty());

    // 4) 外部删掉 tempPort 后，对 setProtocolParam 与 addPort 执行 undo/redo 遇错不崩溃。
    const int tempPortRow =
        s->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), tempPort);
    CHECK(tempPortRow >= 0 && s->removeRow(QStringLiteral("CFGCOMMPORT"), tempPortRow, &error));
    undo.undo();  // setProtocolParam undo（目标行缺失）
    undo.redo();  // setProtocolParam redo（目标行缺失）
    undo.undo();  // setProtocolParam undo（目标行缺失）
    undo.undo();  // addPort undo（目标行缺失）

    // 5) 撤销临时板卡宏，恢复夹具基线状态。
    undo.undo();
    CHECK(board(s, tempBoard, "SECTID") == QStringLiteral("<无此行>"));
    CHECK(s->reload(&error));
    CHECK(s->rowCount(QStringLiteral("CFGCOMMPORT")) == 1);
    CHECK(unit(s, QStringLiteral("1"), "PORTLOGICID").isEmpty());
}

void checkCommValidatorAndRepair(StudioStore *s) {
    QString error;
    // 在独立测试场景下校验 7 大通讯规则与自动纠偏（漂移 CHANNELID / 改名刷新 / 统计列刷新）。
    const int pRow =
        s->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), QStringLiteral("50"));
    CHECK(pRow >= 0);
    if (pRow < 0) {
        return;
    }
    // 1) 构造漂移 IP 冲突 + 自指备用口 + CAN 非法速率等错误，验证 validateCommConfig 全部命中。
    QHash<QString, QString> badEth;
    badEth.insert(QStringLiteral("IFUSEFLOATIP"), QStringLiteral("1"));
    badEth.insert(QStringLiteral("PARANETADDR"), QStringLiteral("192.0.2.10"));
    badEth.insert(QStringLiteral("PARANETADDRB"), QStringLiteral("198.51.100.10"));
    badEth.insert(QStringLiteral("SLAVEPORTINSECTID"),
                  s->cell(QStringLiteral("CFGCOMMPORT"), pRow, QStringLiteral("PORTINSECTID")));
    CHECK(s->updateCells(QStringLiteral("CFGCOMMPORT"), pRow, badEth, &error));

    // 插入一个非法 CFGHOST（挂采集口 + 坏白名单 IP + 不存在的 FILTERYX）和一个漂移的 CFGDIAODUSIG。
    const auto insertRowMap = [s, &error](const char *table, const QHash<QString, QString> &vals) {
        const QString t = QLatin1String(table);
        arp::studio::RecordRow row = s->blankRow(t);
        for (QHash<QString, QString>::const_iterator it = vals.constBegin(); it != vals.constEnd();
             ++it) {
            const int c = s->columnIndex(t, it.key());
            if (c >= 0) {
                row[c] = it.value();
            }
        }
        return s->insertRow(t, row, &error);
    };

    QHash<QString, QString> host;
    host.insert(QStringLiteral("ID"), QStringLiteral("99"));
    host.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    host.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    host.insert(QStringLiteral("HOSTNO"), QStringLiteral("9"));
    host.insert(QStringLiteral("ISUSED"), QStringLiteral("1"));
    host.insert(QStringLiteral("DDNO"), QStringLiteral("1"));
    host.insert(QStringLiteral("SECTID"),
                s->cell(QStringLiteral("CFGCOMMPORT"), pRow, QStringLiteral("SECTID")));
    host.insert(QStringLiteral("MASTERPORTINSECTID"),
                s->cell(QStringLiteral("CFGCOMMPORT"), pRow, QStringLiteral("PORTINSECTID")));
    host.insert(QStringLiteral("NETPORTPARAM"), QStringLiteral("1,2404,999.1.1.1"));
    host.insert(QStringLiteral("FILTERYX"), QStringLiteral("99999"));
    CHECK(insertRowMap("CFGHOST", host));

    QHash<QString, QString> yc;
    yc.insert(QStringLiteral("YCSIGNALID"), QStringLiteral("501"));
    yc.insert(QStringLiteral("YCSIGNALNAME"), QStringLiteral("改名后母线电压"));
    yc.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    yc.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
    yc.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    yc.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    yc.insert(QStringLiteral("UNITMODELID"), QStringLiteral("1"));
    yc.insert(QStringLiteral("POINTID"), QStringLiteral("7"));
    yc.insert(QStringLiteral("SEQINNODE"), QStringLiteral("7"));
    yc.insert(QStringLiteral("MMSVARNAME"),
              QStringLiteral("IED1MEAS/MMXU1$MX$PhV$phsA$cVal$mag$f"));
    CHECK(insertRowMap("RTANALOG", yc));

    QHash<QString, QString> sig;
    sig.insert(QStringLiteral("ID"), QStringLiteral("801"));
    sig.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    sig.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    sig.insert(QStringLiteral("DDNO"), QStringLiteral("1"));
    sig.insert(QStringLiteral("DDSEQID"), QStringLiteral("1"));
    sig.insert(QStringLiteral("SIGTYPE"), QStringLiteral("1"));
    sig.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    sig.insert(QStringLiteral("CHANNELID"), QStringLiteral("999"));  // 漂移旧序号
    sig.insert(QStringLiteral("UNITNAME"), QStringLiteral("旧装置名"));
    sig.insert(QStringLiteral("CHANNELNAME"), QStringLiteral("旧点名"));
    sig.insert(QStringLiteral("MMSVARNAME"),
               QStringLiteral("IED1MEAS/MMXU1$MX$PhV$phsA$cVal$mag$f"));
    sig.insert(QStringLiteral("VALIDFLAG"), QStringLiteral("1"));
    sig.insert(QStringLiteral("YCRANGE"), QStringLiteral("-0.5"));
    CHECK(insertRowMap("CFGDIAODUSIG", sig));

    const QVector<arp::studio::ValidationIssue> issues = arp::commcfg::validateCommConfig(s);
    QSet<QString> rules;
    for (int i = 0; i < issues.size(); ++i) {
        rules.insert(issues.at(i).ruleId);
    }
    CHECK(rules.contains(QStringLiteral("COMM.FLOAT_IP")));
    CHECK(rules.contains(QStringLiteral("COMM.REDUNDANT")));
    CHECK(rules.contains(QStringLiteral("COMM.UPSTREAM")));

    // 2) 运行 repairCommConfig：按 (UNITID, MMSVARNAME) 自动纠偏漂移的 CHANNELID=999 ->
    // 7，并刷新改名后的名称与统计列。
    arp::commcfg::CommRepairReport rep1;
    CHECK(arp::commcfg::repairCommConfig(s, &rep1, &error));
    CHECK(rep1.channelIdRepaired == 1);
    CHECK(rep1.namesRefreshed == 1);
    const int sRow =
        s->findRow(QStringLiteral("CFGDIAODUSIG"), QStringLiteral("ID"), QStringLiteral("801"));
    CHECK(sRow >= 0);
    CHECK(s->cell(QStringLiteral("CFGDIAODUSIG"), sRow, QStringLiteral("CHANNELID")) ==
          QLatin1String("7"));
    CHECK(s->cell(QStringLiteral("CFGDIAODUSIG"), sRow, QStringLiteral("UNITNAME")) ==
          QStringLiteral("合成装置一"));
    CHECK(s->cell(QStringLiteral("CFGDIAODUSIG"), sRow, QStringLiteral("CHANNELNAME")) ==
          QStringLiteral("改名后母线电压"));

    // 3) 二次纠偏严格幂等（0 更新）。
    arp::commcfg::CommRepairReport rep2;
    CHECK(arp::commcfg::repairCommConfig(s, &rep2, &error));
    CHECK(rep2.totalUpdated() == 0);

    // 4) COMM-18 回归：ARPSET(SIGTYPE=5) 校验与自动纠偏、4/5 共享控制 DDSEQID(含 0) 判重、
    //    CFGHOST.SECTID=0 通配监控口、双网 NETPORTPARAM B 侧 IP 校验、未挂口 61850 双网校验。
    QHash<QString, QString> ys;
    ys.insert(QStringLiteral("YSSIGNALID"), QStringLiteral("601"));
    ys.insert(QStringLiteral("YSSIGNALNAME"), QStringLiteral("有功功率设定"));
    ys.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    ys.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
    ys.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    ys.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    ys.insert(QStringLiteral("UNITMODELID"), QStringLiteral("1"));
    ys.insert(QStringLiteral("POINTID"), QStringLiteral("9"));
    ys.insert(QStringLiteral("SEQINNODE"), QStringLiteral("9"));
    ys.insert(QStringLiteral("MMSVARNAME"), QStringLiteral("IED1CTRL/GGIO1$SP$AnOut1$setMag$f"));
    CHECK(insertRowMap("ARPSET", ys));

    QHash<QString, QString> yk;
    yk.insert(QStringLiteral("CTRLSIGNALID"), QStringLiteral("701"));
    yk.insert(QStringLiteral("CTRLSIGNALNAME"), QStringLiteral("出口断路器遥控"));
    yk.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    yk.insert(QStringLiteral("BAYID"), QStringLiteral("1"));
    yk.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    yk.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    yk.insert(QStringLiteral("UNITMODELID"), QStringLiteral("1"));
    yk.insert(QStringLiteral("CLOSESEQINNODE"), QStringLiteral("3"));
    CHECK(insertRowMap("RTCONTROL", yk));

    // SIGTYPE=4 与 SIGTYPE=5 同在 DDSEQID=0 时必须检出共享控制序号冲突；且 SIGTYPE=5 漂移 CHANNELID=888 可被自动纠偏为 9。
    QHash<QString, QString> sigCtrl0;
    sigCtrl0.insert(QStringLiteral("ID"), QStringLiteral("802"));
    sigCtrl0.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    sigCtrl0.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    sigCtrl0.insert(QStringLiteral("DDNO"), QStringLiteral("1"));
    sigCtrl0.insert(QStringLiteral("DDSEQID"), QStringLiteral("0"));
    sigCtrl0.insert(QStringLiteral("SIGTYPE"), QStringLiteral("4"));
    sigCtrl0.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    sigCtrl0.insert(QStringLiteral("CHANNELID"), QStringLiteral("3"));
    sigCtrl0.insert(QStringLiteral("VALIDFLAG"), QStringLiteral("1"));
    CHECK(insertRowMap("CFGDIAODUSIG", sigCtrl0));

    QHash<QString, QString> sigYs0;
    sigYs0.insert(QStringLiteral("ID"), QStringLiteral("803"));
    sigYs0.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    sigYs0.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    sigYs0.insert(QStringLiteral("DDNO"), QStringLiteral("1"));
    sigYs0.insert(QStringLiteral("DDSEQID"), QStringLiteral("0"));
    sigYs0.insert(QStringLiteral("SIGTYPE"), QStringLiteral("5"));
    sigYs0.insert(QStringLiteral("UNITID"), QStringLiteral("1"));
    sigYs0.insert(QStringLiteral("CHANNELID"), QStringLiteral("888"));
    sigYs0.insert(QStringLiteral("CHANNELNAME"), QStringLiteral("旧遥设名"));
    sigYs0.insert(QStringLiteral("MMSVARNAME"),
                  QStringLiteral("IED1CTRL/GGIO1$SP$AnOut1$setMag$f"));
    sigYs0.insert(QStringLiteral("VALIDFLAG"), QStringLiteral("1"));
    CHECK(insertRowMap("CFGDIAODUSIG", sigYs0));

    // 新增一个监控口，测试 CFGHOST.SECTID=0 通配不误报错，同时测试双网 NETPORTPARAM 第 2 个(B 网)坏 IP 报错。
    QHash<QString, QString> monPort;
    monPort.insert(QStringLiteral("PORTID"), QStringLiteral("51"));
    monPort.insert(QStringLiteral("PORTLOGICID"), QStringLiteral("151"));
    monPort.insert(QStringLiteral("PORTNAME"), QStringLiteral("对上监控口"));
    monPort.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    monPort.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    monPort.insert(QStringLiteral("SECTID"),
                   s->cell(QStringLiteral("CFGCOMMPORT"), pRow, QStringLiteral("SECTID")));
    monPort.insert(QStringLiteral("PORTINSECTID"), QStringLiteral("8"));
    monPort.insert(QStringLiteral("PORTTYPE"), QStringLiteral("6"));
    monPort.insert(QStringLiteral("PORTUSAGE"), QStringLiteral("0"));
    monPort.insert(QStringLiteral("PORTPROTOCOLID"), QStringLiteral("104"));
    monPort.insert(QStringLiteral("IFOPENED"), QStringLiteral("1"));
    monPort.insert(QStringLiteral("PARANETPORT"), QStringLiteral("2404"));
    CHECK(insertRowMap("CFGCOMMPORT", monPort));

    QHash<QString, QString> wildHost;
    wildHost.insert(QStringLiteral("ID"), QStringLiteral("100"));
    wildHost.insert(QStringLiteral("SITEID"), QStringLiteral("1"));
    wildHost.insert(QStringLiteral("NODEALIAID"), QStringLiteral("10"));
    wildHost.insert(QStringLiteral("HOSTNO"), QStringLiteral("10"));
    wildHost.insert(QStringLiteral("ISUSED"), QStringLiteral("1"));
    wildHost.insert(QStringLiteral("DDNO"), QStringLiteral("1"));
    wildHost.insert(QStringLiteral("SECTID"), QStringLiteral("0"));
    wildHost.insert(QStringLiteral("MASTERPORTINSECTID"), QStringLiteral("8"));
    wildHost.insert(QStringLiteral("NETPORTPARAM"),
                    QStringLiteral("1,2404,192.0.2.10,999.0.2.11"));
    CHECK(insertRowMap("CFGHOST", wildHost));

    const QVector<arp::studio::ValidationIssue> comm18Issues = arp::commcfg::validateCommConfig(s);
    bool sawCtrlYsDupAtZero = false;
    bool sawYsDriftError = false;
    bool sawWildHostMissingPort = false;
    bool sawWildHostBadBNetIp = false;
    for (int i = 0; i < comm18Issues.size(); ++i) {
        const arp::studio::ValidationIssue &iss = comm18Issues.at(i);
        if (iss.objectKey == QStringLiteral("CFGDIAODUSIG:803") &&
            iss.text.contains(QStringLiteral("DDSEQID=0"))) {
            sawCtrlYsDupAtZero = true;
        }
        if (iss.objectKey == QStringLiteral("CFGDIAODUSIG:803") &&
            iss.text.contains(QStringLiteral("SIGTYPE=5"))) {
            sawYsDriftError = true;
        }
        if (iss.pageKey == QStringLiteral("comm.host:100") &&
            iss.objectKey == QStringLiteral("CFGHOST#MASTERPORTINSECTID")) {
            sawWildHostMissingPort = true;
        }
        if (iss.pageKey == QStringLiteral("comm.host:100") &&
            iss.objectKey == QStringLiteral("CFGHOST#NETPORTPARAM") &&
            iss.text.contains(QStringLiteral("999.0.2.11"))) {
            sawWildHostBadBNetIp = true;
        }
    }
    CHECK(sawCtrlYsDupAtZero);
    CHECK(sawYsDriftError);
    CHECK(!sawWildHostMissingPort);
    CHECK(sawWildHostBadBNetIp);

    arp::commcfg::CommRepairReport repYs;
    CHECK(arp::commcfg::repairCommConfig(s, &repYs, &error));
    CHECK(repYs.channelIdRepaired == 1);
    const int ysSigRow =
        s->findRow(QStringLiteral("CFGDIAODUSIG"), QStringLiteral("ID"), QStringLiteral("803"));
    CHECK(ysSigRow >= 0 &&
          s->cell(QStringLiteral("CFGDIAODUSIG"), ysSigRow, QStringLiteral("CHANNELID")) ==
              QLatin1String("9") &&
          s->cell(QStringLiteral("CFGDIAODUSIG"), ysSigRow, QStringLiteral("CHANNELNAME")) ==
              QStringLiteral("有功功率设定"));

    // 清理新增监控口 51，保持后续 checkDoubleNet 端口环境干净。
    const int monPortRow =
        s->findRow(QStringLiteral("CFGCOMMPORT"), QStringLiteral("PORTID"), QStringLiteral("51"));
    CHECK(monPortRow >= 0 && s->removeRow(QStringLiteral("CFGCOMMPORT"), monPortRow, &error));
}

/* 双网一致性（COMM.DOUBLENET）：装置 1、2 挂到网口 50（IEC 104）。装置 1 设成双网、装置和网口的 B 网
 * 地址都空 → 报错，定位到装置；两台装置 A 网 IP 不同 → 警告（104 一个口只连端口地址）；改成 IEC 61850
 * 后不再警告（每台装置各连各的）；装置填上 B网IP 后不再报错。 */
QVector<arp::studio::ValidationIssue> doubleNetIssues(StudioStore *s, int level) {
    QVector<arp::studio::ValidationIssue> picked;
    const QVector<arp::studio::ValidationIssue> issues = arp::commcfg::validateCommConfig(s);
    for (int i = 0; i < issues.size(); ++i) {
        if (issues.at(i).ruleId == QLatin1String("COMM.DOUBLENET") &&
            static_cast<int>(issues.at(i).level) == level) {
            picked.append(issues.at(i));
        }
    }
    return picked;
}

void checkDoubleNet(StudioStore *s) {
    QString error;
    const QString ports = QStringLiteral("CFGCOMMPORT");
    const QString units = QStringLiteral("RTUNITINFO");
    const int pRow = s->findRow(ports, QStringLiteral("PORTID"), QStringLiteral("50"));
    const int u1 = s->findRow(units, QStringLiteral("UNITID"), QStringLiteral("1"));
    const int u2 = s->findRow(units, QStringLiteral("UNITID"), QStringLiteral("2"));
    CHECK(pRow >= 0 && u1 >= 0 && u2 >= 0);
    if (pRow < 0 || u1 < 0 || u2 < 0) {
        return;
    }
    QHash<QString, QString> port;
    port.insert(QStringLiteral("IFUSEFLOATIP"), QStringLiteral("0"));
    port.insert(QStringLiteral("PARANETADDR"), QStringLiteral("192.0.2.20"));
    port.insert(QStringLiteral("PARANETADDRB"), QString());
    port.insert(QStringLiteral("PORTPROTOCOLID"), QStringLiteral("104"));
    CHECK(s->updateCells(ports, pRow, port, &error));
    const QString logic = s->cell(ports, pRow, QStringLiteral("PORTLOGICID"));
    QHash<QString, QString> first;
    first.insert(QStringLiteral("PORTLOGICID"), logic);
    first.insert(QStringLiteral("DOUBLENET"), QStringLiteral("1"));
    first.insert(QStringLiteral("IPA"), QStringLiteral("192.0.2.21"));
    first.insert(QStringLiteral("IPB"), QString());
    first.insert(QStringLiteral("COMMADDR"), QStringLiteral("11"));
    CHECK(s->updateCells(units, u1, first, &error));
    QHash<QString, QString> second;
    second.insert(QStringLiteral("PORTLOGICID"), logic);
    second.insert(QStringLiteral("DOUBLENET"), QStringLiteral("0"));
    second.insert(QStringLiteral("IPA"), QStringLiteral("192.0.2.22"));
    second.insert(QStringLiteral("COMMADDR"), QStringLiteral("12"));
    CHECK(s->updateCells(units, u2, second, &error));

    const int errorLevel = static_cast<int>(arp::studio::MessageLevel::Error);
    const int warningLevel = static_cast<int>(arp::studio::MessageLevel::Warning);
    QVector<arp::studio::ValidationIssue> errors = doubleNetIssues(s, errorLevel);
    CHECK(errors.size() == 1 && errors.first().objectKey == QStringLiteral("RTUNITINFO:1"));
    QVector<arp::studio::ValidationIssue> warnings = doubleNetIssues(s, warningLevel);
    CHECK(warnings.size() == 1 && warnings.first().pageKey == QStringLiteral("comm.port:50"));

    port.clear();
    port.insert(QStringLiteral("PORTPROTOCOLID"), QStringLiteral("61850"));
    CHECK(s->updateCells(ports, pRow, port, &error));
    CHECK(doubleNetIssues(s, warningLevel).isEmpty());
    CHECK(doubleNetIssues(s, errorLevel).size() == 1);

    first.clear();
    first.insert(QStringLiteral("IPB"), QStringLiteral("198.51.100.21"));
    CHECK(s->updateCells(units, u1, first, &error));
    CHECK(doubleNetIssues(s, errorLevel).isEmpty());

    // COMM-18 回归：未挂接任何端口的 61850 装置（PORTLOGICID 为空、PROTOCOL=61850、DOUBLENET=1、缺 IPB）同样报 COMM.DOUBLENET。
    second.clear();
    second.insert(QStringLiteral("PORTLOGICID"), QString());
    second.insert(QStringLiteral("SECTID"), QString());
    second.insert(QStringLiteral("PROTOCOL"), QStringLiteral("61850"));
    second.insert(QStringLiteral("DOUBLENET"), QStringLiteral("1"));
    second.insert(QStringLiteral("IPA"), QStringLiteral("192.0.2.62"));
    second.insert(QStringLiteral("IPB"), QString());
    CHECK(s->updateCells(units, u2, second, &error));
    errors = doubleNetIssues(s, errorLevel);
    CHECK(errors.size() == 1 && errors.first().objectKey == QStringLiteral("RTUNITINFO:2"));
    second.clear();
    second.insert(QStringLiteral("IPB"), QStringLiteral("198.51.100.62"));
    CHECK(s->updateCells(units, u2, second, &error));
    CHECK(doubleNetIssues(s, errorLevel).isEmpty());

    // 核对 COMM.MODBUS_MODEL：非法保留参数报错定位到装置，合法全类型规则零报错。
    first.clear();
    first.insert(QStringLiteral("RESINFO"), QStringLiteral("YTB=06,3104,A|0:4,1,0,FF"));
    CHECK(s->updateCells(units, u1, first, &error));
    {
        bool foundModbusIssue = false;
        const QVector<arp::studio::ValidationIssue> all = arp::commcfg::validateCommConfig(s);
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).ruleId == QLatin1String("COMM.MODBUS_MODEL") &&
                all.at(i).pageKey == QStringLiteral("db.unit:1")) {
                foundModbusIssue = true;
            }
        }
        CHECK(foundModbusIssue);
    }
    first.clear();
    first.insert(
        QStringLiteral("RESINFO"),
        QStringLiteral("YC=03,0000,80,1,2,3,0,00020028;YKB=06,3104,4|3,1,00050002;"
                       "YT=10,3200,4,1,3,1;YTB=06,3104,A|8:4,2,0,A;校时=4000,6,YMDhms"));
    CHECK(s->updateCells(units, u1, first, &error));
    {
        bool foundModbusIssue = false;
        const QVector<arp::studio::ValidationIssue> all = arp::commcfg::validateCommConfig(s);
        for (int i = 0; i < all.size(); ++i) {
            if (all.at(i).ruleId == QLatin1String("COMM.MODBUS_MODEL")) {
                foundModbusIssue = true;
            }
        }
        CHECK(!foundModbusIssue);
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram, "用法：arp_commcfg_tree_check [选项]\n"
                                 "在临时 SQLite 库上核对通讯组态树的板卡、端口、挂接、规约参数与撤销，全部通过返回 0。");
    std::vector<std::string> args;
    const QStringList qtArgs = QCoreApplication::arguments();
    for (int i = 0; i < qtArgs.size(); ++i) {
        args.push_back(qtArgs.at(i).toStdString());
    }
    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    QTemporaryDir dir;
    StudioStore store;
    if (!dir.isValid() || !openStore(dir.path(), &store)) {
        return 1;
    }
    QUndoStack undo;
    CommTreeEditor editor(&store, &undo);
    QString sectId;
    QStringList ports;
    checkNodes(&editor);
    checkBoard(&store, &editor, &sectId, &ports);
    if (ports.size() == 2) {
        checkAddRemovePort(&store, &editor, sectId);
        checkMounts(&store, &editor, sectId, ports);
        checkMountUnits(&store, &editor, &undo, ports);
        checkResInfo(&store, &editor);
        checkRemoveMountedPort(&store, &editor, ports);
        checkUndoAll(&store, &undo, sectId);
    }
    checkUndoAfterTempEditorDestroyed(&store);
    checkCommValidatorAndRepair(&store);
    checkDoubleNet(&store);
    store.detach();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf(
        "PASS: commcfg tree (comm nodes, board, default ports, COM/ETH/CAN ports, single and batch "
        "unit mounts, dispatch mounts, RESINFO, undo, dual-net consistency)\n");
    return 0;
}
