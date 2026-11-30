// arp_system_check：系统级端到端自检（ctest system_flow）。
//
// 用 arp_launcher 的引擎依次拉起 arp_rtdbmng、arp_front、arp_hisstore、arp_scada。仿真对端（IEC 104
// 的 A、B 两侧）由本进程起，端口由系统分配。依次核对：
//   1. 数据从仿真对端经 arp_front 进入实时库：遥测 YC 1 = 1000，遥信 YX 1 = 合；
//   2. arp_hisstore 把实时断面统计进 HTDAYSTORE_DATA：点 1 的最大值是 1000；
//   3. 测试中途仿真对端翻转遥信 YX 2（带时标变位）：HTCOSLOG 里有 YXID 2 的变位，
//      HTSOELOG 里有 YXID 2 的事件，STARTMS 等于发出的时标的毫秒部分；
//   4. 状态套接字快照：四个进程都是 ready 且进程号大于 0；
//   5. 逆序停止后，四个进程都是 stopped。
//
// 实例名、状态套接字名、临时目录、数据库文件都每次运行唯一（CLAUDE.md「自检隔离」）。
// 命令行（均为绝对路径）：
//   arp_system_check <arp_rtdbmng> <arp_front> <arp_hisstore> <arp_scada> <arp_db_sqlite>
//                    <01_schema.sql> <synthetic_fixture.sql> <hisstore_fixture.sql>
// 支持 --help、--version。

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QRandomGenerator>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>

#include "arp/core/cli.h"
#include "arp/core/service_launch.h"
#include "arp/core/text.h"
#include "arp/launcher/config.h"
#include "arp/launcher/launcher.h"
#include "arp/launcher/status_server.h"
#include "arp/rtdb/rtdb_mng.h"
#include "arp/front/testing/peer_server.h"
#include "arp/db/database.h"

namespace {

using arp::front::PeerServer;

// 点号和信号号。合成夹具的 RTDIGITAL 登记了遥信 1、2，HTDAYSTORE 登记了点 1、2，所以遥测映射到 YC
// 1， 稳态遥信映射到 YX 1，中途翻转的遥信映射到 YX 2。
const int kIecPointAnalog = 1003;
const int kIecPointDigital = 1001;
const int kIecPointFlip = 1002;
const qint64 kSignalAnalog = 1;
const qint64 kSignalDigital = 1;
const qint64 kSignalFlip = 2;
const double kExpectedAnalog = 1000.0;
const double kExpectedDigital = 1.0;

const int kStepTimeoutMs = 30000;
const int kHistoryTimeoutMs = 60000;
const char kScadaName[] = "arp_scada";

struct Paths {
    QString rtdbExe;
    QString frontExe;
    QString hisstoreExe;
    QString scadaExe;
    QString sqlDriver;
    QString schemaSql;
    QString operateFixture;
    QString hisstoreFixture;
};

struct Tally {
    int passed;
    int failed;
};

void step(const QString &text) {
    std::cout << QStringLiteral("步骤：%1").arg(text).toUtf8().constData() << "\n";
    std::cout.flush();
}

void expect(Tally *tally, bool ok, const QString &what) {
    if (ok) {
        ++tally->passed;
        std::cout << "  通过：" << what.toUtf8().constData() << "\n";
    } else {
        ++tally->failed;
        std::cout << "  失败：" << what.toUtf8().constData() << "\n";
    }
    std::cout.flush();
}

// 驱动事件循环直到条件成立或超时。仿真对端的连接、状态套接字的应答都在事件循环里完成。
bool waitUntil(const std::function<bool()> &condition, int timeoutMs) {
    QElapsedTimer timer;
    timer.start();
    while (!condition()) {
        if (timer.elapsed() >= timeoutMs) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return true;
}

bool writeText(const QString &path, const QString &text) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text)) {
        return false;
    }
    QTextStream stream(&file);
    stream.setCodec("UTF-8");
    stream << text;
    return true;
}

// 前置进程的配置：一个 IEC 104 端口，A、B 两侧分别指向两个仿真对端。与 arp_front_process_check
// 的写法一致。
QString frontIni(quint16 portA, quint16 portB) {
    const QString loopback = QStringLiteral("127.0.0.1");
    QStringList lines;
    lines << QStringLiteral("[CFGCOMMPORT.1]") << QStringLiteral("PORTID=1")
          << QStringLiteral("PORTPROTOCOLID=104") << QStringLiteral("PORTTYPE=6")
          << QStringLiteral("IFOPENED=1") << QStringLiteral("PARANETPORT=%1").arg(portA)
          << QStringLiteral("PARANETADDR=%1").arg(loopback)
          << QStringLiteral("PARANETADDRB=%1").arg(loopback) << QStringLiteral("DOUBLENET=1")
          << QStringLiteral("BDOUBLENET=1") << QStringLiteral("DOUBLEMAINORMAINSLAVE=0")
          << QStringLiteral("PORTA=%1").arg(portA) << QStringLiteral("PORTB=%1").arg(portB)
          << QStringLiteral("COMMONADDRESS=7") << QStringLiteral("POLLINGINTV=1000")
          << QStringLiteral("YX.%1=%2").arg(kIecPointDigital).arg(kSignalDigital)
          << QStringLiteral("YX.%1=%2").arg(kIecPointFlip).arg(kSignalFlip)
          << QStringLiteral("YC.%1=%2").arg(kIecPointAnalog).arg(kSignalAnalog);
    return lines.join(QStringLiteral("\n")) + QStringLiteral("\n");
}

QString databaseIni(const QString &library, const QString &databaseFile) {
    QStringList lines;
    lines << QStringLiteral("driver=sqlite") << QStringLiteral("library=%1").arg(library)
          << QStringLiteral("host=") << QStringLiteral("port=0")
          << QStringLiteral("database=%1").arg(databaseFile) << QStringLiteral("user=");
    return lines.join(QStringLiteral("\n")) + QStringLiteral("\n");
}

// 历史库查询的回调：把每一行的列收成字符串。
int collectRow(void *userData, int columnCount, const char *const *columnNames,
               const char *const *values) {
    (void)columnNames;
    QList<QStringList> *rows = static_cast<QList<QStringList> *>(userData);
    if (columnCount <= 0 || values == nullptr) {
        return 0;
    }
    QStringList row;
    for (int i = 0; i < columnCount; ++i) {
        row << (values[i] == nullptr ? QString() : QString::fromUtf8(values[i]));
    }
    rows->append(row);
    return 0;
}

// 在 HTDAYSTORE_DATA 里找点 1 的最大值是 1000 的行。
bool historyHasAnalog(arp::db::Database &db, bool *found) {
    QList<QStringList> rows;
    QString error;
    if (!db.query(QStringLiteral("SELECT LINKID, MAXVALUE FROM HTDAYSTORE_DATA WHERE LINKID = 1"),
                  collectRow, &rows, &error)) {
        return false;
    }
    *found = false;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).size() == 2 && rows.at(i).at(1).toDouble() == kExpectedAnalog) {
            *found = true;
        }
    }
    return true;
}

// 执行一条 COUNT(*) 查询，返回计数；查询失败返回 -1。
qint64 countRows(arp::db::Database &db, const QString &sql) {
    QList<QStringList> rows;
    QString error;
    if (!db.query(sql, collectRow, &rows, &error) || rows.isEmpty() || rows.at(0).isEmpty()) {
        return -1;
    }
    return rows.at(0).at(0).toLongLong();
}

// 状态套接字：客户端在工作线程里阻塞读取，主线程继续跑事件循环应答。
bool readStatusInWorker(const QString &socketName, QStringList *lines, QString *error) {
    std::atomic<bool> finished(false);
    bool ok = false;
    QString readError;
    std::thread client([&]() {
        ok = arp::launcher::readStatus(socketName, 10000, lines, &readError);
        finished = true;
    });
    waitUntil([&finished]() { return finished.load(); }, 20000);
    client.join();
    *error = readError;
    return ok;
}

int runFlow(const Paths &paths, Tally *tally) {
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::cout << "失败：无法创建临时目录\n";
        return 1;
    }
    const QString root = dir.path();
    const QString instance = QStringLiteral("sys_%1_%2")
                                 .arg(QCoreApplication::applicationPid())
                                 .arg(QRandomGenerator::global()->generate());
    const QString socketName = QStringLiteral("arp_system_check_%1_%2")
                                   .arg(QCoreApplication::applicationPid())
                                   .arg(QRandomGenerator::global()->generate());
    const QString databaseFile = QDir(root).filePath(QStringLiteral("hist.sqlite"));
    const QString databaseIniPath = QDir(root).filePath(QStringLiteral("database.ini"));
    const QString frontIniPath = QDir(root).filePath(QStringLiteral("front.ini"));
    const QString launcherIniPath = QDir(root).filePath(QStringLiteral("launcher.ini"));

    // 1. 仿真对端：IEC 104 的 A、B 两侧，端口由系统分配。
    step(QStringLiteral("起两个 IEC 104 仿真对端（端口由系统分配）"));
    PeerServer *peerA = new PeerServer(PeerServer::Kind::Iec104);
    PeerServer *peerB = new PeerServer(PeerServer::Kind::Iec104);
    const bool peersUp = peerA->listen() && peerB->listen();
    expect(tally, peersUp, QStringLiteral("仿真对端监听成功"));
    if (!peersUp) {
        delete peerA;
        delete peerB;
        return 1;
    }

    // 2. 配置文件与合成历史库。
    step(QStringLiteral("写临时配置，建合成历史库（建库脚本与两份夹具）"));
    const bool written = writeText(frontIniPath, frontIni(peerA->port(), peerB->port())) &&
                         writeText(databaseIniPath, databaseIni(paths.sqlDriver, databaseFile));
    expect(tally, written, QStringLiteral("写出 front.ini 与 database.ini"));
    arp::db::Database db;
    QString error;
    int statements = 0;
    const bool built = written && db.loadFromIni(databaseIniPath, &error) && db.open(&error) &&
                       db.execScript(paths.schemaSql, &statements, &error) &&
                       db.execScript(paths.operateFixture, &statements, &error) &&
                       db.execScript(paths.hisstoreFixture, &statements, &error);
    db.close();
    expect(tally, built, QStringLiteral("建库与两份夹具成功 ") + error);

    // 3. 启动配置：四个进程。路径用相对 workdir（临时目录）的写法，不含空格。
    step(QStringLiteral("写 launcher.ini，按依赖拉起进程"));
    const qint64 clockStart = QDateTime(QDate(2026, 11, 9), QTime(23, 50, 0)).toMSecsSinceEpoch();
    const auto targetLine = [](const QString &path) {
        return arp::core::isServiceModulePath(path) ? QStringLiteral("module=%1").arg(path)
                                                    : QStringLiteral("program=%1").arg(path);
    };
    QStringList ini;
    ini << QStringLiteral("[launcher]") << QStringLiteral("log_dir=logs")
        << QStringLiteral("workdir=.") << QStringLiteral("stop_timeout_ms=3000")
        << QStringLiteral("backoff_base_ms=500") << QStringLiteral("backoff_max_ms=4000")
        << QStringLiteral("restart_window_ms=600000")
        << QStringLiteral("status_name=%1").arg(socketName) << QStringLiteral("[arp_rtdbmng]")
        << targetLine(paths.rtdbExe)
        << QStringLiteral("args=--instance %1 --analog 16 --digital 16").arg(instance)
        << QStringLiteral("ready_ms=1000") << QStringLiteral("restart_limit=2")
        << QStringLiteral("[arp_front]") << targetLine(paths.frontExe)
        << QStringLiteral("args=--instance %1 --config front.ini").arg(instance)
        << QStringLiteral("depends=arp_rtdbmng") << QStringLiteral("ready_ms=1500")
        << QStringLiteral("restart_limit=2") << QStringLiteral("[arp_hisstore]")
        << targetLine(paths.hisstoreExe)
        << QStringLiteral(
               "args=--instance %1 --db-config database.ini --tick-ms 200 "
               "--flush-ms 1000 --clock-start-ms %2 --clock-scale 1000")
               .arg(instance)
               .arg(clockStart)
        << QStringLiteral("depends=arp_rtdbmng") << QStringLiteral("ready_ms=1000")
        << QStringLiteral("restart_limit=2")
        << QStringLiteral("[%1]").arg(QLatin1String(kScadaName))
        << targetLine(paths.scadaExe)
        << QStringLiteral("args=--instance %1 --db-config database.ini").arg(instance)
        << QStringLiteral("depends=arp_rtdbmng,arp_front") << QStringLiteral("ready_ms=1000")
        << QStringLiteral("restart_limit=2");
    const bool launcherIniWritten =
        writeText(launcherIniPath, ini.join(QStringLiteral("\n")) + QStringLiteral("\n"));
    expect(tally, launcherIniWritten, QStringLiteral("写出 launcher.ini"));

    // 自检可执行文件在 bin/tests/，服务宿主 arp_service 在上一级 bin/；Linux 上 bin/ 不在 PATH。
    const QString appDir = QCoreApplication::applicationDirPath();
    QStringList searchDirs;
    searchDirs << appDir << QDir::cleanPath(QDir(appDir).filePath(QStringLiteral("..")));
    const QString modParent =
        QDir::cleanPath(QFileInfo(paths.rtdbExe).dir().filePath(QStringLiteral("..")));
    if (!modParent.isEmpty() && !searchDirs.contains(modParent)) {
        searchDirs << modParent;
    }
    arp::launcher::LauncherConfig config;
    QStringList problems;
    arp::launcher::loadConfig(launcherIniPath, &config, &problems);
    problems += arp::launcher::checkConfig(config, searchDirs, true);
    expect(tally, problems.isEmpty(),
           QStringLiteral("launcher.ini 读出并通过检查 ") + problems.join(QStringLiteral("; ")));
    if (!problems.isEmpty()) {
        delete peerA;
        delete peerB;
        return 1;
    }

    arp::launcher::Launcher launcher(config, searchDirs);
    arp::launcher::StatusServer status(&launcher);
    expect(tally, status.listen(socketName, &error), QStringLiteral("状态套接字监听 ") + error);
    expect(tally, launcher.start(&error), QStringLiteral("引擎启动 ") + error);

    const QStringList names = {QStringLiteral("arp_rtdbmng"), QStringLiteral("arp_front"),
                               QStringLiteral("arp_hisstore"), QLatin1String(kScadaName)};
    const bool ready = waitUntil(
        [&launcher, &names]() {
            for (int i = 0; i < names.size(); ++i) {
                if (launcher.state(names.at(i)) != arp::launcher::ProcessState::Ready) {
                    return false;
                }
            }
            return true;
        },
        kStepTimeoutMs);
    expect(tally, ready, QStringLiteral("rtdbmng、front、hisstore、scada 都已就绪"));

    // 4. 实时库：附着并核对数据经前置进了库。
    step(QStringLiteral("附着实时库，核对遥测、遥信断面"));
    arp::rtdb::RtdbMng &rtdb = arp::rtdb::RtdbMng::instance();
    arp::rtdb::WriteStatus attachStatus = rtdb.attachShared(instance.toStdString());
    const bool attached = waitUntil(
        [&rtdb, &attachStatus, &instance]() {
            if (attachStatus == arp::rtdb::kOk) {
                return true;
            }
            attachStatus = rtdb.attachShared(instance.toStdString());
            return attachStatus == arp::rtdb::kOk;
        },
        kStepTimeoutMs);
    expect(tally, attached, QStringLiteral("附着实时库成功"));
    const bool dataArrived = waitUntil(
        [&rtdb]() {
            arp::rtdb::AnalogValue analog;
            arp::rtdb::DigitalValue digital;
            return rtdb.readYc(kSignalAnalog, &analog) && analog.REALVALUE == kExpectedAnalog &&
                   rtdb.readYx(kSignalDigital, &digital) && digital.REALVALUE == kExpectedDigital;
        },
        kStepTimeoutMs);
    expect(tally, dataArrived,
           QStringLiteral("仿真对端的遥测 1000、遥信合经 arp_front 进入实时库"));

    // 5. 历史库：hisstore 把断面统计进 HTDAYSTORE_DATA。
    step(QStringLiteral("核对 HTDAYSTORE_DATA 中点 1 的统计行"));
    arp::db::Database historyDb;
    const bool historyOpen =
        historyDb.loadFromIni(databaseIniPath, &error) && historyDb.open(&error);
    bool historyFound = false;
    const bool historyReady = historyOpen && waitUntil(
                                                 [&historyDb, &historyFound]() {
                                                     QString queryError;
                                                     bool found = false;
                                                     if (!historyHasAnalog(historyDb, &found)) {
                                                         return false;
                                                     }
                                                     historyFound = found;
                                                     return found;
                                                 },
                                                 kHistoryTimeoutMs);
    expect(tally, historyReady && historyFound,
           QStringLiteral("HTDAYSTORE_DATA 有点 1、最大值 1000 的统计行 ") + error);

    // 6. 遥信变位：测试中途，仿真对端翻转遥信 2（点 1002，带时标）。前置把它送进实时库，
    //    scada 写 HTCOSLOG（变位）与 HTSOELOG（事件）。发给正在收数据的那一侧。
    step(QStringLiteral("仿真对端中途翻转遥信 2，核对 HTCOSLOG 与 HTSOELOG"));
    PeerServer *working = peerA->bytesReceived() > 0 ? peerA : peerB;
    // 先合后分。第一次只是建立遥信的状态（scada 没有见过的状态不算变位），第二次分的变位才写 COS。
    // 两次时标相差 1234 毫秒，毫秒部分不同，STARTMS 能分辨是哪一次。
    const QDateTime onTime = QDateTime::currentDateTimeUtc();
    const QDateTime offTime = onTime.addMSecs(1234);
    expect(tally, working->sendSinglePointTime(kIecPointFlip, true, onTime),
           QStringLiteral("仿真对端发出带时标的遥信 2 合"));
    expect(tally, working->sendSinglePointTime(kIecPointFlip, false, offTime),
           QStringLiteral("仿真对端发出带时标的遥信 2 分"));
    const QString cosWhere = QStringLiteral(
                                 "SELECT COUNT(*) FROM HTCOSLOG WHERE YXID = %1 AND OLDVALUE = 1 "
                                 "AND NEWVALUE = 0")
                                 .arg(kSignalFlip);
    const QString soeWhere =
        QStringLiteral("SELECT COUNT(*) FROM HTSOELOG WHERE YXID = %1 AND STARTMS = %2")
            .arg(kSignalFlip)
            .arg(offTime.toMSecsSinceEpoch() % 1000);
    const bool cosWritten =
        waitUntil([&historyDb, &cosWhere]() { return countRows(historyDb, cosWhere) > 0; },
                  kHistoryTimeoutMs);
    expect(tally, cosWritten, QStringLiteral("HTCOSLOG 有遥信 2 的变位行（由合变分）"));
    const bool soeWritten =
        waitUntil([&historyDb, &soeWhere]() { return countRows(historyDb, soeWhere) > 0; },
                  kHistoryTimeoutMs);
    expect(tally, soeWritten,
           QStringLiteral("HTSOELOG 有遥信 2 的事件，STARTMS 等于发出时标的毫秒部分"));
    historyDb.close();

    // 7. 状态快照：四个进程 ready 且有进程号。
    step(QStringLiteral("经状态套接字核对进程状态"));
    QStringList lines;
    QString statusError;
    const bool snapshot = readStatusInWorker(socketName, &lines, &statusError);
    expect(tally, snapshot && lines.size() == 4, QStringLiteral("状态快照有四行 ") + statusError);
    if (snapshot && lines.size() == 4) {
        bool allRunning = true;
        for (int i = 0; i < 4; ++i) {
            const QStringList fields = lines.at(i).split(QLatin1Char('\t'));
            allRunning = allRunning && fields.size() == 7 &&
                         fields.at(1) == QStringLiteral("ready") && fields.at(2).toLongLong() > 0;
        }
        expect(tally, allRunning, QStringLiteral("四个进程都是 ready 且进程号大于 0"));
    }

    // 8. 逆序停止。先分离本进程对实时库的附着：宿主退出时最后一个分离的进程负责删段，
    // 本进程留到退出时才在静态析构里分离，挂住或被杀都会留下无人挂接的残留段。
    step(QStringLiteral("逆序停止，核对全部为 stopped"));
    rtdb.close();
    launcher.stopAll();
    bool allStopped = true;
    for (int i = 0; i < names.size(); ++i) {
        allStopped =
            allStopped && launcher.state(names.at(i)) == arp::launcher::ProcessState::Stopped;
    }
    expect(tally, allStopped, QStringLiteral("四个进程停止后都是 stopped"));

    delete peerA;
    delete peerB;
    return tally->failed == 0 ? 0 : 1;
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli("arp_system_check",
                       "用法：arp_system_check <arp_rtdbmng> <arp_front> <arp_hisstore> "
                       "<arp_scada> <arp_db_sqlite> "
                       "<01_schema.sql> <synthetic_fixture.sql> <hisstore_fixture.sql>");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    const std::vector<std::string> &args = cli.positional();
    if (args.size() != 8) {
        std::cerr << "arp_system_check: 需要 8 个路径参数，用 --help 查看用法\n";
        return arp::core::kExitUsage;
    }
    Paths paths;
    paths.rtdbExe = QString::fromStdString(args[0]);
    paths.frontExe = QString::fromStdString(args[1]);
    paths.hisstoreExe = QString::fromStdString(args[2]);
    paths.scadaExe = QString::fromStdString(args[3]);
    paths.sqlDriver = QString::fromStdString(args[4]);
    paths.schemaSql = QString::fromStdString(args[5]);
    paths.operateFixture = QString::fromStdString(args[6]);
    paths.hisstoreFixture = QString::fromStdString(args[7]);

    Tally tally = {0, 0};
    const int rc = runFlow(paths, &tally);
    // 输出接管道时是全缓冲：立即刷出，之后在析构里出问题也能看到总结行，便于定位挂在哪一段。
    std::cout << "arp_system_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项" << std::endl;
    return rc == 0 && tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
