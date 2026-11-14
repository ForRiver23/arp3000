// arp_commcfg_tree_check：通讯组态树的数据操作自检。
// 临时 SQLite 库执行建库脚本和合成夹具（tests/tree_fixture.sql），经 StudioStore 接库，用 CommTreeEditor：
//   1. 新建板卡：板卡行的各列，按型号生成的两个缺省端口（只取本型号的）及其照抄的参数；
//   2. 增加串口（板内序号接着编、缺省参数）、删除端口；
//   3. 挂装置：装置的 PORTLOGICID、NODEALIAID、SECTID、MAINPORTINSECTID 等于端口的；装置挂不到监控口；
//   4. 挂调度通道：调度的 NODEALIAID、SECTALIAID、SLAVEPORTINSECTID，端口用途改成监控；
//   5. 规约参数写进端口的保留信息列：原有的其他内容原样保留，同一个键原地替换，超过 480 字节拒绝；
//   6. 删除挂着装置的端口：装置留下、挂接列清空；
//   7. 全部撤销后与夹具一致。
// 每一步都从库里重读后核对（不是只看缓存）。全部通过返回 0。

#include "arp/commcfg/comm_tree_editor.h"

#include "arp/config/comm_mount.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/studio/studio_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QUndoStack>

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
    CHECK(port(s, serial, "PORTINSECTID") == QLatin1String("1") && port(s, serial, "PORTTYPE") == QLatin1String("1"));
    CHECK(port(s, serial, "PORTNAME") == QStringLiteral("合成串口") && port(s, serial, "PORTPROTOCOLID") == QLatin1String("103"));
    CHECK(port(s, serial, "PARAASYNBAUD") == QLatin1String("19200") && port(s, serial, "PARAASYNCHECKBIT") == QLatin1String("2"));
    CHECK(port(s, serial, "SECTID") == *sectId && port(s, serial, "NODEALIAID") == QLatin1String("1"));
    CHECK(port(s, serial, "PORTUSAGE") == QLatin1String("0") && port(s, serial, "IFOPENED") == QLatin1String("1"));
    CHECK(port(s, net, "PORTINSECTID") == QLatin1String("2") && port(s, net, "PORTTYPE") == QLatin1String("2"));
    CHECK(port(s, net, "PARANETPORT") == QLatin1String("2404") && port(s, net, "PORTPROTOCOLID") == QLatin1String("104"));
    CHECK(port(s, serial, "PORTLOGICID") != port(s, net, "PORTLOGICID"));
}

void checkAddRemovePort(StudioStore *s, CommTreeEditor *editor, const QString &sectId) {
    QString error;
    const QString added = editor->addPort(sectId, arp::commcfg::PortKind::Serial, &error);
    CHECK(!added.isEmpty());
    CHECK(port(s, added, "PORTINSECTID") == QLatin1String("3") && port(s, added, "PORTTYPE") == QLatin1String("1"));
    CHECK(port(s, added, "PARAASYNBAUD") == QLatin1String("9600") && port(s, added, "PARAASYNCHECKBIT") == QLatin1String("0"));
    CHECK(editor->removePort(added, &error));
    CHECK(port(s, added, "PORTID") == QStringLiteral("<无此行>"));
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
    CHECK(editor->unitsOfPort(serial) == QStringList() << QStringLiteral("1"));
    CHECK(editor->unitsWithoutPort() == QStringList() << QStringLiteral("2"));

    CHECK(editor->mountDispatch(QStringLiteral("1"), net, &error));
    CHECK(dispatch(s, QStringLiteral("1"), "SECTALIAID") == board(s, sectId, "SECTALIAID"));
    CHECK(dispatch(s, QStringLiteral("1"), "SLAVEPORTINSECTID") == QLatin1String("2"));
    CHECK(dispatch(s, QStringLiteral("1"), "NODEALIAID") == QLatin1String("1"));
    CHECK(port(s, net, "PORTUSAGE") == QLatin1String("1"));
    CHECK(editor->dispatchesOfPort(net) == QStringList() << QStringLiteral("1"));
    // 监控口挂不了装置，挂着调度通道的口改不回采集。
    CHECK(!editor->mountUnit(QStringLiteral("2"), net, &error));
    CHECK(!editor->setPortUse(net, arp::commcfg::PortUse::Acquisition, &error));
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
    checkBoard(&store, &editor, &sectId, &ports);
    if (ports.size() == 2) {
        checkAddRemovePort(&store, &editor, sectId);
        checkMounts(&store, &editor, sectId, ports);
        checkResInfo(&store, &editor);
        checkRemoveMountedPort(&store, &editor, ports);
        checkUndoAll(&store, &undo, sectId);
    }
    store.detach();
    if (g_fails != 0) {
        std::fprintf(stderr, "%s: %d check(s) failed\n", kProgram, g_fails);
        return 1;
    }
    std::printf("PASS: commcfg tree (board, default ports, ports, unit and dispatch mounts, RESINFO, undo)\n");
    return 0;
}
