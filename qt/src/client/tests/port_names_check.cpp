/*
 * arp_client_ports_check：报文监视的端口从配置库读出来，名字和挂法同组态树。
 *   arp_client_ports_check <arp_db_sqlite> <01_schema.sql>
 * 在临时 SQLite 库里放合成的两个节点、两块板卡、三个通讯口（一个是物理网口模板）和几个装置，核对：
 * 端口名（COM1、ETH1 自起的名字）、规约名（查不到写「未选规约」）、用途、所属节点（别名一样用别名，
 * 否则名称用「/」连）、板卡和次序、是否启用；没挂通讯口的 61850 装置按 -(UNITID + 1) 列出（装置 1
 * 是 -2，不和「没有端口」-1 撞）、写装置名，挂了口的、不是 61850 的不列；端口名的写法；没有打开的库报错。
 */

#include "port_names.h"

#include "arp/db/database.h"
#include "arp/proto_page/port_directory.h"
#include "arp/proto_page/proto_page_ui.h"

#include <QCoreApplication>
#include <QFile>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include <cstdio>

namespace {

const char kProgram[] = "arp_client_ports_check";

int g_failures = 0;
int g_checks = 0;

void printLine(FILE *stream, const QString &text) {
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text << QLatin1Char('\n');
}

void expect(bool ok, const QString &what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        printLine(stderr, QString::fromLatin1(kProgram) + QStringLiteral(": ") + what);
    }
}

bool buildDatabase(const QString &driver, const QString &schema, const QString &dir,
                   arp::db::Database *db, QString *error) {
    const QString ini = dir + QStringLiteral("/ports.ini");
    QFile file(ini);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        *error = QStringLiteral("无法写入临时配置");
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(driver, dir + QStringLiteral("/ports.sqlite"))
                   .toUtf8());
    file.close();
    int statements = 0;
    return db->loadFromIni(ini, error) && db->open(error) &&
           db->execScript(schema, &statements, error);
}

}  // namespace

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    const QStringList args = QCoreApplication::arguments();
    if (args.contains(QStringLiteral("--help"))) {
        printLine(stdout,
                  QStringLiteral("用法：arp_client_ports_check <arp_db_sqlite> <01_schema.sql>\n"
                                 "核对报文监视的端口名从配置库读出。通过返回 0。"));
        return 0;
    }
    if (args.contains(QStringLiteral("--version"))) {
        printLine(stdout, QStringLiteral("arp_client_ports_check 0.1.0"));
        return 0;
    }
    if (args.size() != 3) {
        printLine(stderr,
                  QStringLiteral("arp_client_ports_check: 需要 <arp_db_sqlite> <01_schema.sql>"));
        return 2;
    }
    arp::proto_page::PortTable table;
    QString error;
    arp::db::Database closed;
    expect(!arp::loadPortNames(&closed, &table, &error) && !error.isEmpty(),
           QStringLiteral("没有打开的库也读出了端口名"));

    QTemporaryDir dir;
    arp::db::Database db;
    if (!dir.isValid() || !buildDatabase(args.at(1), args.at(2), dir.path(), &db, &error)) {
        printLine(stderr, QStringLiteral("arp_client_ports_check: 建不了临时库：") + error);
        return 1;
    }
    const char *const nodeColumns =
        "INSERT INTO \"RTNODEINFO\" (\"NODEID\", \"NODENAME\", \"NODEALIAID\", "
        "\"NODEALIANAME\", \"SITEID\", \"NODETYPE\", \"HOSTSLAVEPROP\") VALUES ";
    const char *const sectionColumns =
        "INSERT INTO \"CFGSECTION\" (\"SECTID\", \"SECTNAME\", \"NODEALIAID\", \"SEQINNODE\", "
        "\"SECTTYPE\") VALUES ";
    const char *const portColumns =
        "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", \"SECTID\", "
        "\"PORTINSECTID\", \"PORTTYPE\", \"PORTPROTOCOLID\", \"PORTUSAGE\", \"IFOPENED\", "
        "\"PORTLOGICID\") VALUES ";
    const char *const modelColumns =
        "INSERT INTO \"CFGUNITMODEL\" (\"UNITMODELID\", \"UNITMODELNAME\", "
        "\"BHEVENTTERMINALSTART\", \"BHSELFTERMINALSTART\", \"UNITTYPE\", \"SUPPORTOPERPROP\", "
        "\"VIRTUALFLAG\", \"COMPANYNAME\") VALUES ";
    const char *const unitColumns =
        "INSERT INTO \"RTUNITINFO\" (\"UNITID\", \"UNITNAME\", \"SITEID\", \"NODEALIAID\", "
        "\"UNITMODELID\", \"UNITOPERPROP\", \"RETURNTYPE\", \"PORTLOGICID\", \"PROTOCOL\", "
        "\"POWERON\") VALUES ";
    const QStringList inserts =
        QStringList()
        << QStringLiteral(
               "INSERT INTO \"PROTOCOLS\" (\"ID\", \"PROTOCOLID\", "
               "\"PROTOCOLNAME\") VALUES (1, 104, '合成规约104'), "
               "(2, 61850, '合成规约61850')")
        << QString::fromUtf8(nodeColumns) + QStringLiteral(
                                                "(11, '合成前置甲', 1, '合成前置', 1, 1, 1), "
                                                "(12, '合成前置乙', 1, '合成前置', 1, 1, 2), "
                                                "(21, '合成远动甲', 2, '甲', 1, 9, 1), "
                                                "(22, '合成远动乙', 2, '乙', 1, 9, 2)")
        << QString::fromUtf8(sectionColumns) +
               QStringLiteral("(3, '合成网口板', 1, 2, 0), (4, '合成串口板', 1, 1, 0)")
        << QString::fromUtf8(portColumns) + QStringLiteral(
                                                "(1, '合成端口一', 1, 3, 1, 6, 104, 1, 1, 101), "
                                                "(7, 'COM 2', 2, NULL, 2, 2, 999, 0, NULL, 107), "
                                                "(8, '合成模板', 1, 3, 3, 0, 104, 1, 1, 108)")
        << QString::fromUtf8(modelColumns) + QStringLiteral(
                                                 "(1, '合成61850型', 0, 0, 6, 0, 0, '合成厂'), "
                                                 "(2, '合成型', 0, 0, 1, 0, 0, '合成厂')")
        << QString::fromUtf8(unitColumns) +
               QStringLiteral(
                   "(1, '合成装置一', 1, 1, 1, 0, 0, NULL, NULL, NULL), "
                   "(5, '合成装置五', 1, 1, 1, 0, 0, NULL, NULL, 0), "
                   "(6, '合成装置六', 1, 2, 2, 0, 0, NULL, 61850, NULL), "
                   "(9, '合成装置九', 1, 1, 1, 0, 0, 101, NULL, NULL), "
                   "(10, '合成装置十', 1, 1, 2, 0, 0, NULL, 104, NULL)");
    for (int i = 0; i < inserts.size(); ++i) {
        expect(db.exec(inserts.at(i), &error), QStringLiteral("写合成数据失败：") + error);
    }
    expect(arp::loadPortNames(&db, &table, &error) &&
               table.portIds() == (QList<qint64>() << -7 << -6 << -2 << 1 << 7),
           QStringLiteral("列出的不是 1、7 号口和 1、5、6 号 61850 装置（-2、-6、-7）：") + error);
    arp::proto_page::PortInfo unitOne;
    expect(table.portInfo(-2, &unitOne) && unitOne.name == QStringLiteral("合成装置一") &&
               unitOne.order == 1 && unitOne.opened && arp::proto_page::hasPort(-2),
           QStringLiteral("装置 1 没按 -2 列出，或和「没有端口」-1 撞"));
    arp::proto_page::PortInfo first;
    expect(table.portInfo(1, &first) && first.name == QStringLiteral("ETH1 合成端口一") &&
               first.protocolName == QStringLiteral("合成规约104") &&
               first.usage == QStringLiteral("采集") && first.node == 1 &&
               first.nodeName == QStringLiteral("合成前置") && first.board == 3 &&
               first.boardName == QStringLiteral("合成网口板") && first.boardOrder == 2 &&
               first.order == 1 && first.opened && first.link == arp::proto_page::PortLink::Unknown,
           QStringLiteral("1 号口的名称、规约、用途、节点、板卡或启用不对：") + first.name +
               first.nodeName);
    arp::proto_page::PortInfo seventh;
    expect(table.portInfo(7, &seventh) && seventh.name == QStringLiteral("COM2") &&
               seventh.protocolName == QStringLiteral("未选规约") &&
               seventh.usage == QStringLiteral("监控") && seventh.node == 2 &&
               seventh.nodeName == QStringLiteral("合成远动甲 / 合成远动乙") &&
               seventh.board == -1 && !seventh.opened,
           QStringLiteral("7 号口（名字就是短名、规约查不到、监控口、不归板卡、启用为空）不对：") +
               seventh.name + seventh.nodeName);
    arp::proto_page::PortInfo fifth;
    arp::proto_page::PortInfo sixth;
    expect(table.portInfo(-6, &fifth) && fifth.name == QStringLiteral("合成装置五") &&
               fifth.protocolName == QStringLiteral("合成规约61850") && fifth.node == 1 &&
               fifth.nodeName == QStringLiteral("合成前置") && fifth.board == -1 && !fifth.opened &&
               table.portInfo(-7, &sixth) && sixth.opened,
           QStringLiteral("没挂口的 61850 装置名称、节点或启用（POWERON）不对"));
    expect(
        arp::proto_page::ProtoPageUi::portLabel(1, &table) ==
                QStringLiteral("ETH1 合成端口一 · 合成规约104 · 采集") &&
            arp::proto_page::ProtoPageUi::portLabel(-7, &table) ==
                QStringLiteral("合成装置六 · 合成规约61850") &&
            arp::proto_page::ProtoPageUi::portLabel(5, &table) == QStringLiteral("端口 5"),
        QStringLiteral("端口名的写法不对：") + arp::proto_page::ProtoPageUi::portLabel(1, &table));
    if (g_failures > 0) {
        return 1;
    }
    printLine(stdout, QStringLiteral("arp_client_ports_check: %1 项核对通过").arg(g_checks));
    return 0;
}
