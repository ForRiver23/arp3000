/*
 * arp_client_ports_check：报文监视的端口名从配置库读出来。
 *   arp_client_ports_check <arp_db_sqlite> <01_schema.sql>
 * 在临时 SQLite 库里放合成的两个端口和一条规约名，核对端口表里的名称与规约名，规约编号查不到时
 * 只有端口名；报文表的端口列按端口表写；没有打开的库报错。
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
    const QStringList inserts =
        QStringList()
        << QStringLiteral(
               "INSERT INTO \"PROTOCOLS\" (\"ID\", \"PROTOCOLID\", \"PROTOCOLNAME\") "
               "VALUES (1, 104, '合成规约104')")
        << QStringLiteral(
               "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", "
               "\"PORTINSECTID\", \"PORTTYPE\", \"PORTPROTOCOLID\") "
               "VALUES (1, '合成端口一', 1, 1, 2, 104)")
        << QStringLiteral(
               "INSERT INTO \"CFGCOMMPORT\" (\"PORTID\", \"PORTNAME\", \"NODEALIAID\", "
               "\"PORTINSECTID\", \"PORTTYPE\", \"PORTPROTOCOLID\") "
               "VALUES (7, '合成端口七', 1, 2, 0, 999)");
    for (int i = 0; i < inserts.size(); ++i) {
        expect(db.exec(inserts.at(i), &error), QStringLiteral("写合成数据失败：") + error);
    }
    expect(arp::loadPortNames(&db, &table, &error) && table.size() == 2,
           QStringLiteral("没有读出两个端口：") + error);
    arp::proto_page::PortInfo first;
    arp::proto_page::PortInfo seventh;
    expect(table.portInfo(1, &first) && first.name == QStringLiteral("合成端口一") &&
               first.protocolName == QStringLiteral("合成规约104") &&
               first.link == arp::proto_page::PortLink::Unknown,
           QStringLiteral("1 号端口的名称或规约名不对"));
    expect(table.portInfo(7, &seventh) && seventh.name == QStringLiteral("合成端口七") &&
               seventh.protocolName.isEmpty(),
           QStringLiteral("规约查不到时不是只有端口名"));
    expect(arp::proto_page::ProtoPageUi::portLabel(1, &table) ==
                   QStringLiteral("合成端口一 合成规约104") &&
               arp::proto_page::ProtoPageUi::portLabel(5, &table) == QStringLiteral("端口 5"),
           QStringLiteral("端口名的写法不对"));
    if (g_failures > 0) {
        return 1;
    }
    printLine(stdout, QStringLiteral("arp_client_ports_check: %1 项核对通过").arg(g_checks));
    return 0;
}
