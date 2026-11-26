// arp_standby_product_check：主备节点产品程序 arp_standby 的端到端自检。
//   arp_standby_product_check --standby <arp_standby> --host <arp_rtdbmng> --driver <arp_db_sqlite>
//                             --schema <01_schema.sql> --fixture <synthetic_fixture.sql>
// 两台「机器」在本机上：各一个 arp_rtdbmng（实例名带进程号和随机后缀）、
// 一个临时 SQLite 库（结构 + 合成点表 + 两行合成 RTNODEINFO）和一个 arp_standby。
// 两个节点的地址取库里的 NODEIP1、NODEIP2：本机回环的不同地址
// （127.0.0.1/2 是 A 网，127.0.0.3/4 是 B 网），端口相同、每次运行随机取，绑不上时换一段重试。
// 核对：
// - 两个节点都打印 ARP_READY；
// - 库里 RTNODEINFO 写回一主一备（偏好为主的 node_a 当主）；
// - 主机实时库里写一个合成点表里的遥测断面值，几秒内出现在备机实时库里（断面同步按点表取点号）；
// - SIGTERM 后两个节点和两个宿主都正常退出，不留共享段。

#include "arp/core/process_stop.h"
#include "arp/core/service_launch.h"
#include "arp/core/cli.h"
#include "arp/core/text.h"
#include "arp/db/database.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace {

const char kProgram[] = "arp_standby_product_check";
// 节点绑不上端口时的退出码（standby_pair_node.h 的 kNodeExitNetworkUnavailable）。
const int kExitNetworkUnavailable = 3;
const int kWaitMs = 15000;

int g_checks = 0;
int g_failures = 0;

void expect(bool ok, const char *what)
{
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::fprintf(stderr, "%s: 失败：%s\n", kProgram, what);
    }
}

struct Tools {
    QString standby;
    QString host;
    QString driver;
    QString schema;
    QString fixture;
};

/* 一个子进程：读 stdout 等就绪行，收尾先 SIGTERM 再兜底 kill。 */
class Child {
public:
    ~Child() { stop(); }

    void start(const QString &program, const QStringList &args)
    {
        m_output.clear();
        m_process.setProcessChannelMode(QProcess::SeparateChannels);
        arp::core::prepareGracefulStop(&m_process);
        QString launchProg;
        QStringList launchArgs;
        arp::core::resolveServiceLaunch(program, args, &launchProg, &launchArgs);
        m_process.start(launchProg, launchArgs);
    }

    bool waitReady(int timeoutMs)
    {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < timeoutMs) {
            if (m_process.state() == QProcess::NotRunning) {
                return false;
            }
            m_process.waitForReadyRead(100);
            m_output += m_process.readAllStandardOutput();
            if (m_output.contains("ARP_READY")) {
                return true;
            }
        }
        return false;
    }

    int exitCode() const
    {
        return m_process.state() == QProcess::NotRunning ? m_process.exitCode() : -1;
    }

    QByteArray errors() { return m_process.readAllStandardError(); }

    bool stop()
    {
        if (m_process.state() == QProcess::NotRunning) {
            return true;
        }
        // SIGTERM；Windows 上发 CTRL_BREAK（arp/core/process_stop.h），产品程序都按正常停止收尾。
        if (arp::core::requestGracefulStop(&m_process) && m_process.waitForFinished(5000)) {
            return m_process.exitStatus() == QProcess::NormalExit;
        }
        m_process.kill();
        m_process.waitForFinished(2000);
        return false;
    }

private:
    QProcess m_process;
    QByteArray m_output;
};

bool makeDatabase(const Tools &tools, const QString &dir, const QString &tag, QString *iniPath)
{
    *iniPath = QDir(dir).filePath(tag + QStringLiteral(".ini"));
    QFile file(*iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(tools.driver, QDir(dir).filePath(tag + QStringLiteral(".db")))
                   .toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(*iniPath, &error) || !db.open(&error)
        || !db.execScript(tools.schema, &statements, &error)
        || !db.execScript(tools.fixture, &statements, &error)) {
        std::fprintf(stderr, "%s: 建库：%s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    const QString insert = QStringLiteral(
        "INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, NODEALIANAME, SITEID, NODETYPE, "
        "NODEIP1, NODEIP2, HOSTSLAVEPROP, SERVERLINKYD) VALUES (?, ?, 1, ?, 1, 1, ?, ?, ?, 1)");
    QList<arp::DbParam> a;
    a << arp::DbParam::integerParam(1) << arp::DbParam::text(QStringLiteral("node_a"))
      << arp::DbParam::text(QStringLiteral("node_a"))
      << arp::DbParam::text(QStringLiteral("127.0.0.1"))
      << arp::DbParam::text(QStringLiteral("127.0.0.3")) << arp::DbParam::integerParam(1);
    QList<arp::DbParam> b;
    b << arp::DbParam::integerParam(2) << arp::DbParam::text(QStringLiteral("node_b"))
      << arp::DbParam::text(QStringLiteral("node_b"))
      << arp::DbParam::text(QStringLiteral("127.0.0.2"))
      << arp::DbParam::text(QStringLiteral("127.0.0.4")) << arp::DbParam::integerParam(2);
    if (!db.execParams(insert, a, &error) || !db.execParams(insert, b, &error)) {
        std::fprintf(stderr, "%s: 写节点表：%s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    return true;
}

/* 单网 + 同等主备属性 + 仅靠 SYSINFOTABLE.DEFAULTMAINSERVER 选主（回归：对端节点名与单网配置）。 */
bool makeSingleNetDefaultMasterDb(const Tools &tools, const QString &dir, const QString &tag,
                                  QString *iniPath)
{
    *iniPath = QDir(dir).filePath(tag + QStringLiteral(".ini"));
    QFile file(*iniPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(QStringLiteral("driver=sqlite\nlibrary=%1\nhost=\nport=0\ndatabase=%2\nuser=\n")
                   .arg(tools.driver, QDir(dir).filePath(tag + QStringLiteral(".db")))
                   .toUtf8());
    file.close();
    arp::db::Database db;
    QString error;
    int statements = 0;
    if (!db.loadFromIni(*iniPath, &error) || !db.open(&error)
        || !db.execScript(tools.schema, &statements, &error)
        || !db.execScript(tools.fixture, &statements, &error)) {
        std::fprintf(stderr, "%s: 单网建库：%s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    // 两节点 HOSTSLAVEPROP 相同（都为 1），只配 A 网（NODEIP2 为 NULL），仅靠 DEFAULTMAINSERVER=node_b 选主。
    const QString insert = QStringLiteral(
        "INSERT INTO RTNODEINFO (NODEID, NODENAME, NODEALIAID, NODEALIANAME, SITEID, NODETYPE, "
        "NODEIP1, NODEIP2, HOSTSLAVEPROP, SERVERLINKYD) VALUES (?, ?, 1, ?, 1, 1, ?, NULL, 1, 1)");
    QList<arp::DbParam> a;
    a << arp::DbParam::integerParam(1) << arp::DbParam::text(QStringLiteral("node_a"))
      << arp::DbParam::text(QStringLiteral("node_a"))
      << arp::DbParam::text(QStringLiteral("127.0.0.1"));
    QList<arp::DbParam> b;
    b << arp::DbParam::integerParam(2) << arp::DbParam::text(QStringLiteral("node_b"))
      << arp::DbParam::text(QStringLiteral("node_b"))
      << arp::DbParam::text(QStringLiteral("127.0.0.2"));
    if (!db.execParams(insert, a, &error) || !db.execParams(insert, b, &error)
        || !db.exec(QStringLiteral("DELETE FROM SYSINFOTABLE"), &error)
        || !db.exec(QStringLiteral("INSERT INTO SYSINFOTABLE (SERVERMODE, CONTROLSTATE, NETMODE, "
                                   "DEFAULTMAINSERVER) VALUES (1, 0, 0, 'node_b')"),
                    &error)) {
        std::fprintf(stderr, "%s: 写单网节点配置：%s\n", kProgram, error.toUtf8().constData());
        return false;
    }
    return true;
}

/* 库里两行 RTNODEINFO 的 MAINSLAVESTATUS，按 NODENAME 排：「node_a 的值 node_b 的值」。 */
QString roles(const QString &iniPath)
{
    arp::db::Database db;
    QString error;
    QList<arp::DbRow> rows;
    if (!db.loadFromIni(iniPath, &error) || !db.open(&error)
        || !db.queryRows(QStringLiteral("SELECT MAINSLAVESTATUS FROM RTNODEINFO ORDER BY NODENAME"),
                         QList<arp::DbParam>(), &rows, &error)) {
        return QString();
    }
    QStringList parts;
    for (int i = 0; i < rows.size(); ++i) {
        parts << (rows.at(i).at(0).isNull() ? QStringLiteral("-") : rows.at(i).at(0).text());
    }
    return parts.join(QLatin1Char(' '));
}

bool waitFor(const std::function<bool()> &done, int timeoutMs)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < timeoutMs) {
        if (done()) {
            return true;
        }
        QThread::msleep(100);
    }
    return done();
}

/* 主机实时库写一个遥测断面值，备机实时库读到同样的值。 */
bool syncedToStandby(const std::string &master, const std::string &standby, double value)
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    if (db.attachShared(master) != arp::rtdb::kOk) {
        return false;
    }
    arp::rtdb::AnalogValue analog = arp::rtdb::AnalogValue();
    analog.YCSIGNALID = 2;
    analog.REALVALUE = value;
    analog.CURRENTTIMETAG = 1;
    const bool written = db.updateYcImage(analog) == arp::rtdb::kOk;
    db.close();
    if (!written) {
        return false;
    }
    return waitFor(
        [&db, &standby, value]() {
            if (db.attachShared(standby) != arp::rtdb::kOk) {
                return false;
            }
            arp::rtdb::AnalogValue read = arp::rtdb::AnalogValue();
            const bool found = db.readYc(2, &read) && std::fabs(read.REALVALUE - value) < 1e-9;
            db.close();
            return found;
        },
        kWaitMs);
}

int run(const Tools &tools)
{
    QTemporaryDir dir;
    QString iniA;
    QString iniB;
    if (!dir.isValid() || !makeDatabase(tools, dir.path(), QStringLiteral("a"), &iniA)
        || !makeDatabase(tools, dir.path(), QStringLiteral("b"), &iniB)) {
        return 1;
    }
    const QString suffix = QStringLiteral("%1x%2")
                               .arg(QCoreApplication::applicationPid())
                               .arg(QRandomGenerator::global()->bounded(1000000));
    const QString instanceA = QStringLiteral("arpsta") + suffix;
    const QString instanceB = QStringLiteral("arpstb") + suffix;
    const QString bus = QStringLiteral("standby_product_") + suffix;
    Child hostA;
    Child hostB;
    const QStringList hostArgs = QStringList()
                                 << QStringLiteral("--analog") << QStringLiteral("64")
                                 << QStringLiteral("--digital") << QStringLiteral("64")
                                 << QStringLiteral("--power") << QStringLiteral("64");
    hostA.start(tools.host, QStringList() << QStringLiteral("--instance") << instanceA << hostArgs);
    hostB.start(tools.host, QStringList() << QStringLiteral("--instance") << instanceB << hostArgs);
    expect(hostA.waitReady(kWaitMs) && hostB.waitReady(kWaitMs), "两个实时库宿主就绪");

    Child nodeA;
    Child nodeB;
    bool ready = false;
    for (int attempt = 0; attempt < 5 && !ready; ++attempt) {
        const int port = 20000 + QRandomGenerator::global()->bounded(6000) * 2;
        const QStringList common = QStringList()
                                   << QStringLiteral("--port-a") << QString::number(port)
                                   << QStringLiteral("--port-b") << QString::number(port + 1)
                                   << QStringLiteral("--bus-name") << bus;
        nodeA.start(tools.standby, QStringList()
                                       << QStringLiteral("--instance") << instanceA
                                       << QStringLiteral("--name") << QStringLiteral("node_a")
                                       << QStringLiteral("--db-config") << iniA << common);
        nodeB.start(tools.standby, QStringList()
                                       << QStringLiteral("--instance") << instanceB
                                       << QStringLiteral("--name") << QStringLiteral("node_b")
                                       << QStringLiteral("--db-config") << iniB << common);
        const bool readyA = nodeA.waitReady(kWaitMs);
        const bool readyB = nodeB.waitReady(kWaitMs);
        ready = readyA && readyB;
        if (!ready) {
            const bool portBusy = nodeA.exitCode() == kExitNetworkUnavailable
                                  || nodeB.exitCode() == kExitNetworkUnavailable;
            std::fprintf(stderr, "%s: 节点没有就绪（端口 %d）：%s%s\n", kProgram, port,
                         nodeA.errors().constData(), nodeB.errors().constData());
            nodeA.stop();
            nodeB.stop();
            if (!portBusy) {
                break;
            }
        }
    }
    expect(ready, "两个 arp_standby 都打印 ARP_READY");
    if (ready) {
        expect(waitFor([&iniA]() { return roles(iniA) == QStringLiteral("1 2"); }, kWaitMs),
               "主机库里 RTNODEINFO 写回 node_a 主、node_b 备");
        expect(waitFor([&iniB]() { return roles(iniB) == QStringLiteral("1 2"); }, kWaitMs),
               "备机库里 RTNODEINFO 写回 node_a 主、node_b 备");
        expect(syncedToStandby(instanceA.toStdString(), instanceB.toStdString(), 321.5),
               "主机断面上合成点表的遥测 2 同步到备机（点号来自点表）");
    }
    if (arp::core::gracefulStopAvailable()) {
        expect(nodeA.stop() && nodeB.stop(), "两个节点收到 SIGTERM 后正常退出");
        expect(hostA.stop() && hostB.stop(), "两个宿主收到 SIGTERM 后正常退出");
    } else {
        // Windows 上本进程没有控制台（CI 里）：发不出 CTRL_BREAK，只能强制结束，正常退出不适用。
        nodeA.stop();
        nodeB.stop();
        hostA.stop();
        hostB.stop();
        std::printf("信息：没有控制台，发不出 CTRL_BREAK，正常退出这一项不适用\n");
    }

    // 第二组：单网 + 同等 HOSTSLAVEPROP + 仅靠 DEFAULTMAINSERVER=node_b 选主（核对对端节点名与单网模式）。
    QString singleIniA;
    QString singleIniB;
    if (!makeSingleNetDefaultMasterDb(tools, dir.path(), QStringLiteral("sa"), &singleIniA)
        || !makeSingleNetDefaultMasterDb(tools, dir.path(), QStringLiteral("sb"), &singleIniB)) {
        return 1;
    }
    const QString singleInstA = QStringLiteral("arpssa") + suffix;
    const QString singleInstB = QStringLiteral("arpssb") + suffix;
    const QString singleBus = QStringLiteral("standby_single_") + suffix;
    Child singleHostA;
    Child singleHostB;
    singleHostA.start(tools.host,
                      QStringList() << QStringLiteral("--instance") << singleInstA << hostArgs);
    singleHostB.start(tools.host,
                      QStringList() << QStringLiteral("--instance") << singleInstB << hostArgs);
    expect(singleHostA.waitReady(kWaitMs) && singleHostB.waitReady(kWaitMs),
           "单网验证：两个实时库宿主就绪");
    Child singleNodeA;
    Child singleNodeB;
    bool singleReady = false;
    for (int attempt = 0; attempt < 5 && !singleReady; ++attempt) {
        const int port = 20000 + QRandomGenerator::global()->bounded(6000) * 2;
        const QStringList common = QStringList()
                                   << QStringLiteral("--port-a") << QString::number(port)
                                   << QStringLiteral("--bus-name") << singleBus
                                   << QStringLiteral("--start-wait-ms") << QStringLiteral("2000");
        singleNodeA.start(tools.standby, QStringList()
                                             << QStringLiteral("--instance") << singleInstA
                                             << QStringLiteral("--name") << QStringLiteral("node_a")
                                             << QStringLiteral("--db-config") << singleIniA
                                             << common);
        singleNodeB.start(tools.standby, QStringList()
                                             << QStringLiteral("--instance") << singleInstB
                                             << QStringLiteral("--name") << QStringLiteral("node_b")
                                             << QStringLiteral("--db-config") << singleIniB
                                             << common);
        singleReady = singleNodeA.waitReady(kWaitMs) && singleNodeB.waitReady(kWaitMs);
        if (!singleReady) {
            const bool portBusy = singleNodeA.exitCode() == kExitNetworkUnavailable
                                  || singleNodeB.exitCode() == kExitNetworkUnavailable;
            singleNodeA.stop();
            singleNodeB.stop();
            if (!portBusy) {
                break;
            }
        }
    }
    expect(singleReady, "单网验证：两个 arp_standby 都打印 ARP_READY");
    if (singleReady) {
        expect(waitFor([&singleIniA]() { return roles(singleIniA) == QStringLiteral("2 1"); },
                       kWaitMs),
               "单网 DEFAULTMAINSERVER=node_b：node_a 库写回 node_a 备(2)、node_b 主(1)");
        expect(waitFor([&singleIniB]() { return roles(singleIniB) == QStringLiteral("2 1"); },
                       kWaitMs),
               "单网 DEFAULTMAINSERVER=node_b：node_b 库写回 node_a 备(2)、node_b 主(1)");
    }
    singleNodeA.stop();
    singleNodeB.stop();
    singleHostA.stop();
    singleHostB.stop();
    return g_failures == 0 ? 0 : 1;
}

} // namespace

int main(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli(kProgram,
                       "用法：arp_standby_product_check --standby <arp_standby> --host "
                       "<arp_rtdbmng> --driver <arp_db_sqlite> --schema <01_schema.sql> "
                       "--fixture <synthetic_fixture.sql>");
    cli.addOption("standby", true, "arp_standby 路径");
    cli.addOption("host", true, "arp_rtdbmng 路径");
    cli.addOption("driver", true, "arp_db_sqlite 驱动路径");
    cli.addOption("schema", true, "SQLite 建库脚本");
    cli.addOption("fixture", true, "合成点表夹具");
    int exitCode = 0;
    std::vector<std::string> args;
    const QStringList arguments = QCoreApplication::arguments();
    for (int i = 0; i < arguments.size(); ++i) {
        args.push_back(arguments.at(i).toStdString());
    }
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    Tools tools;
    tools.standby = QString::fromStdString(cli.value("standby"));
    tools.host = QString::fromStdString(cli.value("host"));
    tools.driver = QString::fromStdString(cli.value("driver"));
    tools.schema = QString::fromStdString(cli.value("schema"));
    tools.fixture = QString::fromStdString(cli.value("fixture"));
    if (tools.standby.isEmpty() || tools.host.isEmpty() || tools.driver.isEmpty()
        || tools.schema.isEmpty() || tools.fixture.isEmpty()) {
        std::fprintf(stderr, "%s: 五个路径都要给（用 --help 查看用法）\n", kProgram);
        return arp::core::kExitUsage;
    }
    const int rc = run(tools);
    std::printf("%s: %s，%d 项核对，失败 %d 项\n", kProgram, rc == 0 ? "通过" : "失败", g_checks,
                g_failures);
    return rc;
}
