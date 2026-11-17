// arp_launcher_run_check：拉起与守护的运行时自检（ctest launcher_run）。
//
// 受管子进程就是本程序自己，用 --child 模式运行：
//   --child steady                    打印就绪行，然后一直运行
//   --child crash-after --delay N     打印就绪行，运行 N 毫秒后以 3 退出
//   --child segv --delay N            按产品程序的方式装上崩溃报告，打印就绪行，N 毫秒后空指针写
//
// 场景 A：依赖顺序启动，下游在上游就绪后才启动，逆序停止。
// 场景 B：崩溃后按指数退避重启（50、100 毫秒），窗口内超过 restart_limit 标记失败，
//         并停掉下游；同时通过状态套接字读一份快照。
// 场景 F：真正的崩溃（空指针写）记成 crash 事件，带信号号或异常码和崩溃报告的文件名；
//         子进程按 ARP_LOG_DIR 把运行日志和报告写进 launcher 的日志目录。
//
// 状态套接字名每次运行唯一（进程号加随机数），临时目录用 QTemporaryDir（CLAUDE.md「自检隔离」）。
// 支持 --help、--version。

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>

#if defined(_WIN32)
#include <fcntl.h>
#include <io.h>
#else
#include <sys/resource.h>
#endif
#include <cstdlib>
#include <functional>
#include <iostream>
#include <string>
#include <thread>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QByteArray>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRandomGenerator>
#include <QStringList>
#include <QTemporaryDir>

#include "arp/core/cli.h"
#include "arp/core/product_runtime.h"
#include "arp/core/text.h"
#include "arp/launcher/config.h"
#include "arp/launcher/launcher.h"
#include "arp/launcher/status_server.h"

namespace {

const char kChildSteady[] = "steady";
const char kChildCrashAfter[] = "crash-after";
const char kChildGraceful[] = "graceful";
const char kChildCrlf[] = "crlf";
const char kChildSegv[] = "segv";
const char kReadyLine[] = "ARP_READY";
const char kByeLine[] = "ARP_BYE";
const int kChildCrashExitCode = 3;

// 优雅停止的子进程：收到 SIGTERM（Unix）或 CTRL_BREAK（Windows）后打印 ARP_BYE，以 0 退出。
volatile std::sig_atomic_t g_gracefulStop = 0;

#if defined(_WIN32)
BOOL WINAPI onConsoleEvent(DWORD type) {
    if (type == CTRL_BREAK_EVENT) {
        g_gracefulStop = 1;
        return TRUE;
    }
    return FALSE;
}
#else
void onTermSignal(int) { g_gracefulStop = 1; }
#endif

int runGracefulChild() {
#if defined(_WIN32)
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
#else
    std::signal(SIGTERM, onTermSignal);
#endif
    std::printf("%s\n", kReadyLine);
    std::fflush(stdout);
    while (g_gracefulStop == 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::printf("%s\n", kByeLine);
    std::fflush(stdout);
    return 0;
}

// CRLF 行尾的就绪行：二进制写出 "ARP_READY\r\n"，不依赖平台的文本模式换行转换。
// 引擎要把行尾的 \r 去掉再比较，所以这一行仍然算就绪。
int runCrlfChild() {
#if defined(_WIN32)
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    const char kCrlfReady[] = "ARP_READY\r\n";
    std::fwrite(kCrlfReady, 1, sizeof(kCrlfReady) - 1, stdout);
    std::fflush(stdout);
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

// 真正崩溃的子进程：与产品程序一样装上崩溃报告和运行日志（目录来自 launcher 设的 ARP_LOG_DIR），
// 就绪后过 delayMs 毫秒写空指针。
int runSegvChild(int delayMs) {
#if !defined(_WIN32)
    // 不留 core 文件：自检只看崩溃报告。
    struct rlimit noCore;
    noCore.rlim_cur = 0;
    noCore.rlim_max = 0;
    setrlimit(RLIMIT_CORE, &noCore);
#endif
    arp::core::startProductRuntime();
    std::printf("%s\n", kReadyLine);
    std::fflush(stdout);
    std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
    qWarning("即将崩溃");
    // 指向 volatile：否则这次写入没人读，会被当作无用的存储优化掉。
    volatile int *volatile target = nullptr;
    *target = 42;
    return 0;
}

// 子进程模式。
int runChild(const std::string &mode, int delayMs) {
    std::printf("%s\n", kReadyLine);
    std::fflush(stdout);
    if (mode == kChildCrashAfter) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
        return kChildCrashExitCode;
    }
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
}

struct Tally {
    int passed;
    int failed;
};

void expect(Tally *tally, bool ok, const QString &what) {
    if (ok) {
        ++tally->passed;
    } else {
        ++tally->failed;
        std::cerr << "FAIL: " << what.toUtf8().constData() << "\n";
    }
}

int indexOf(const QStringList &items, const QString &text) {
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i) == text) {
            return i;
        }
    }
    return -1;
}

// first 在 second 之前出现，且两者都出现过。
bool before(const QStringList &events, const QString &first, const QString &second) {
    const int a = indexOf(events, first);
    const int b = indexOf(events, second);
    return a >= 0 && b >= 0 && a < b;
}

bool anyStartsWith(const QStringList &items, const QString &prefix) {
    for (int i = 0; i < items.size(); ++i) {
        if (items.at(i).startsWith(prefix)) {
            return true;
        }
    }
    return false;
}

// 驱动事件循环直到条件成立或超时。状态推进、状态套接字的连接都在事件循环里完成。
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

arp::launcher::LauncherConfig baseConfig(const QString &logDir) {
    arp::launcher::LauncherConfig config;
    config.logDir = logDir;
    config.stopTimeoutMs = 300;
    config.backoffBaseMs = 50;
    config.backoffMaxMs = 2000;
    config.restartWindowMs = 600000;
    config.statusName = QString();
    return config;
}

arp::launcher::ProcessSpec childSpec(const QString &name, const QStringList &args,
                                     const QStringList &dependsOn, int restartLimit) {
    arp::launcher::ProcessSpec spec;
    spec.name = name;
    spec.program = QCoreApplication::applicationFilePath();
    spec.args = args;
    spec.dependsOn = dependsOn;
    spec.autostart = true;
    spec.restartLimit = restartLimit;
    spec.readyMs = 3000;
    spec.readyText = QString::fromLatin1(kReadyLine);
    return spec;
}

QStringList steadyArgs() {
    return QStringList() << QStringLiteral("--child") << QString::fromLatin1(kChildSteady);
}

QStringList crashArgs(int delayMs) {
    return QStringList() << QStringLiteral("--child") << QString::fromLatin1(kChildCrashAfter)
                         << QStringLiteral("--delay") << QString::number(delayMs);
}

// 场景 A：alpha <- beta <- gamma 依次启动，就绪后下游才启动；停止时逆序。
void scenarioOrderAndStop(Tally *tally, const QString &logDir) {
    arp::launcher::LauncherConfig config = baseConfig(logDir);
    config.processes.append(childSpec(QStringLiteral("alpha"), steadyArgs(), QStringList(), 3));
    config.processes.append(childSpec(QStringLiteral("beta"), steadyArgs(),
                                      QStringList() << QStringLiteral("alpha"), 3));
    config.processes.append(childSpec(QStringLiteral("gamma"), steadyArgs(),
                                      QStringList() << QStringLiteral("beta"), 3));

    arp::launcher::Launcher launcher(config, QStringList());
    QString error;
    expect(tally, launcher.start(&error), QStringLiteral("场景A：start 成功 ") + error);

    const bool allReady = waitUntil(
        [&launcher]() {
            return launcher.state(QStringLiteral("alpha")) == arp::launcher::ProcessState::Ready &&
                   launcher.state(QStringLiteral("beta")) == arp::launcher::ProcessState::Ready &&
                   launcher.state(QStringLiteral("gamma")) == arp::launcher::ProcessState::Ready;
        },
        20000);
    expect(tally, allReady, QStringLiteral("场景A：三个进程都就绪"));

    // 运行中的进程有进程号（大于 0），停止后不再有。
    const QStringList runningLines = launcher.statusLines();
    bool allHavePid = runningLines.size() == 3;
    for (int i = 0; allHavePid && i < runningLines.size(); ++i) {
        const QStringList fields = runningLines.at(i).split(QLatin1Char('\t'));
        allHavePid = fields.size() == 7 && fields.at(2).toLongLong() > 0;
    }
    expect(tally, allHavePid, QStringLiteral("场景A：运行中的进程状态行带正的进程号"));

    QStringList events = launcher.events();
    expect(tally,
           before(events, QStringLiteral("start alpha"), QStringLiteral("start beta")) &&
               before(events, QStringLiteral("start beta"), QStringLiteral("start gamma")),
           QStringLiteral("场景A：按依赖顺序启动"));
    expect(tally,
           before(events, QStringLiteral("ready alpha"), QStringLiteral("start beta")) &&
               before(events, QStringLiteral("ready beta"), QStringLiteral("start gamma")),
           QStringLiteral("场景A：下游在上游就绪后才启动"));

    launcher.stopAll();
    events = launcher.events();
    expect(tally,
           before(events, QStringLiteral("stopped gamma"), QStringLiteral("stopped beta")) &&
               before(events, QStringLiteral("stopped beta"), QStringLiteral("stopped alpha")),
           QStringLiteral("场景A：逆序停止"));
    expect(tally,
           launcher.state(QStringLiteral("alpha")) == arp::launcher::ProcessState::Stopped &&
               launcher.state(QStringLiteral("beta")) == arp::launcher::ProcessState::Stopped &&
               launcher.state(QStringLiteral("gamma")) == arp::launcher::ProcessState::Stopped,
           QStringLiteral("场景A：停止后三个进程都是 stopped"));
}

// 场景 B：xcrash 就绪后 300 毫秒崩溃，restart_limit 为 2；ydown 依赖它。
void scenarioCrashAndFail(Tally *tally, const QString &logDir) {
    arp::launcher::LauncherConfig config = baseConfig(logDir);
    config.processes.append(childSpec(QStringLiteral("xcrash"), crashArgs(300), QStringList(), 2));
    config.processes.append(childSpec(QStringLiteral("ydown"), steadyArgs(),
                                      QStringList() << QStringLiteral("xcrash"), 3));

    arp::launcher::Launcher launcher(config, QStringList());
    QString error;
    expect(tally, launcher.start(&error), QStringLiteral("场景B：start 成功 ") + error);

    const bool failed = waitUntil(
        [&launcher]() {
            return launcher.state(QStringLiteral("xcrash")) == arp::launcher::ProcessState::Failed;
        },
        30000);
    expect(tally, failed,
           QStringLiteral("场景B：窗口内超过 restart_limit 后 xcrash 标记为 failed"));
    expect(tally, launcher.state(QStringLiteral("ydown")) == arp::launcher::ProcessState::Blocked,
           QStringLiteral("场景B：下游 ydown 被停掉，状态为 blocked"));

    const QStringList events = launcher.events();
    expect(tally, before(events, QStringLiteral("ready xcrash"), QStringLiteral("start ydown")),
           QStringLiteral("场景B：ydown 在 xcrash 就绪后启动"));
    expect(tally,
           before(events, QStringLiteral("restart xcrash delay=50"),
                  QStringLiteral("restart xcrash delay=100")) &&
               before(events, QStringLiteral("restart xcrash delay=100"),
                      QStringLiteral("failed xcrash")),
           QStringLiteral("场景B：退避按 50、100 毫秒指数增长，然后 failed"));
    expect(tally, anyStartsWith(events, QStringLiteral("blocked ydown ")),
           QStringLiteral("场景B：有 ydown 被停掉的事件"));
    expect(tally,
           indexOf(events, QStringLiteral("exit xcrash 3")) >= 0 &&
               !anyStartsWith(events, QStringLiteral("crash xcrash ")),
           QStringLiteral("场景B：以退出码结束记成 exit，不记成 crash"));

    // 状态套接字：名字每次运行唯一。客户端在工作线程里阻塞读取，主线程继续跑事件循环来应答。
    const QString socketName = QStringLiteral("arp_launcher_run_check_%1_%2")
                                   .arg(QCoreApplication::applicationPid())
                                   .arg(QRandomGenerator::global()->generate());
    arp::launcher::StatusServer server(&launcher);
    expect(tally, server.listen(socketName, &error),
           QStringLiteral("场景B：状态套接字监听 ") + error);

    std::atomic<bool> finished(false);
    bool readOk = false;
    QStringList lines;
    QString readError;
    std::thread client([&]() {
        readOk = arp::launcher::readStatus(socketName, 10000, &lines, &readError);
        finished = true;
    });
    waitUntil([&finished]() { return finished.load(); }, 20000);
    client.join();
    server.close();

    expect(tally, readOk && lines.size() == 2,
           QStringLiteral("场景B：状态快照读出两行 ") + readError);
    if (lines.size() == 2) {
        const QStringList xFields = lines.at(0).split(QLatin1Char('\t'));
        const QStringList yFields = lines.at(1).split(QLatin1Char('\t'));
        // 版本 2 字段：name state pid restarts uptime_ms last_exit reason。
        expect(tally,
               xFields.size() == 7 && xFields.at(0) == QStringLiteral("xcrash") &&
                   xFields.at(1) == QStringLiteral("failed") &&
                   xFields.at(2) == QStringLiteral("-") && xFields.at(3) == QStringLiteral("2") &&
                   xFields.at(5) == QStringLiteral("3"),
               QStringLiteral("场景B：xcrash 快照：failed、无进程号、重启 2 次、最后退出码 3"));
        expect(tally,
               yFields.size() == 7 && yFields.at(0) == QStringLiteral("ydown") &&
                   yFields.at(1) == QStringLiteral("blocked") &&
                   yFields.at(2) == QStringLiteral("-"),
               QStringLiteral("场景B：ydown 快照：blocked、无进程号"));
    }
}

// 场景 D：优雅停止。子进程收到 SIGTERM（Unix）或 CTRL_BREAK（Windows）会打印 ARP_BYE 再退出。
// 停止必须完成（状态 stopped）。能否收到优雅信号取决于是否有控制台；没有时回落到 kill，
// 这里只把结果作为信息输出，不作为失败条件（CI 的 Windows 作业可能没有控制台）。
void scenarioGracefulStop(Tally *tally, const QString &logDir) {
    arp::launcher::LauncherConfig config = baseConfig(logDir);
    config.stopTimeoutMs = 1500;
    config.processes.append(
        childSpec(QStringLiteral("gentle"),
                  QStringList() << QStringLiteral("--child") << QString::fromLatin1(kChildGraceful),
                  QStringList(), 3));

    arp::launcher::Launcher launcher(config, QStringList());
    QString error;
    expect(tally, launcher.start(&error), QStringLiteral("场景D：start 成功 ") + error);
    const bool ready = waitUntil(
        [&launcher]() {
            return launcher.state(QStringLiteral("gentle")) == arp::launcher::ProcessState::Ready;
        },
        20000);
    expect(tally, ready, QStringLiteral("场景D：进程就绪"));

    launcher.stopAll();
    expect(tally, launcher.state(QStringLiteral("gentle")) == arp::launcher::ProcessState::Stopped,
           QStringLiteral("场景D：停止后状态为 stopped"));

    QFile log(QDir(logDir).filePath(QStringLiteral("gentle.log")));
    bool graceful = false;
    if (log.open(QIODevice::ReadOnly)) {
        graceful = QString::fromUtf8(log.readAll()).contains(QString::fromLatin1(kByeLine));
    }
    std::cout << "信息：优雅停止"
              << (graceful ? "已生效（子进程打印了 ARP_BYE）"
                           : "未生效（没有控制台或信号不可达，已回落到 kill）")
              << "\n";
}

// 场景 E：就绪行带 CRLF 行尾也判定为就绪。ready_ms 设得很大，所以只能靠就绪行转为 ready。
void scenarioCrlfReady(Tally *tally, const QString &logDir) {
    arp::launcher::LauncherConfig config = baseConfig(logDir);
    config.processes.append(
        childSpec(QStringLiteral("crlf"),
                  QStringList() << QStringLiteral("--child") << QString::fromLatin1(kChildCrlf),
                  QStringList(), 3));
    config.processes.last().readyMs = 60000;

    arp::launcher::Launcher launcher(config, QStringList());
    QString error;
    expect(tally, launcher.start(&error), QStringLiteral("场景E：start 成功 ") + error);
    const bool ready = waitUntil(
        [&launcher]() {
            return launcher.state(QStringLiteral("crlf")) == arp::launcher::ProcessState::Ready;
        },
        10000);
    expect(tally, ready,
           QStringLiteral("场景E：ARP_READY\\r\\n 的就绪行判定为就绪（不等 ready_ms）"));
    launcher.stopAll();

    // 日志里的行不带 \r：行尾的回车已经去掉。
    QFile log(QDir(logDir).filePath(QStringLiteral("crlf.log")));
    QString content;
    if (log.open(QIODevice::ReadOnly)) {
        content = QString::fromUtf8(log.readAll());
    }
    expect(tally,
           content.contains(QStringLiteral("ARP_READY")) && !content.contains(QLatin1Char('\r')),
           QStringLiteral("日志里的就绪行没有残留 \\r"));
}

// 场景 F：fcrash 就绪后 200 毫秒写空指针，restart_limit 为 1：崩溃一次后重启，第二次标记 failed。
void scenarioRealCrash(Tally *tally, const QString &logDir) {
    arp::launcher::LauncherConfig config = baseConfig(logDir);
    config.processes.append(
        childSpec(QStringLiteral("fcrash"),
                  QStringList() << QStringLiteral("--child") << QString::fromLatin1(kChildSegv)
                                << QStringLiteral("--delay") << QStringLiteral("200"),
                  QStringList(), 1));

    arp::launcher::Launcher launcher(config, QStringList());
    QString error;
    expect(tally, launcher.start(&error), QStringLiteral("场景F：start 成功 ") + error);
    const bool failed = waitUntil(
        [&launcher]() {
            return launcher.state(QStringLiteral("fcrash")) == arp::launcher::ProcessState::Failed;
        },
        30000);
    expect(tally, failed, QStringLiteral("场景F：崩溃两次后标记为 failed"));

    const QStringList events = launcher.events();
#if defined(_WIN32)
    const QString crashPrefix = QStringLiteral("crash fcrash code=0xC0000005 report=");
    const QString suffix = QStringLiteral(".dmp");
#else
    const QString crashPrefix = QStringLiteral("crash fcrash signal=11 report=");
    const QString suffix = QStringLiteral(".txt");
#endif
    QString report;
    for (int i = 0; i < events.size() && report.isEmpty(); ++i) {
        if (events.at(i).startsWith(crashPrefix)) {
            report = events.at(i).mid(crashPrefix.size());
        }
    }
    expect(tally,
           report.startsWith(QStringLiteral("arp_launcher_run_check-")) && report.endsWith(suffix),
           QStringLiteral("场景F：crash 事件带退出码和报告文件名"));
    expect(tally, !anyStartsWith(events, QStringLiteral("exit fcrash ")),
           QStringLiteral("场景F：崩溃不记成 exit"));
    const QString dumps = QDir(logDir).filePath(QStringLiteral("dumps"));
    expect(tally, !report.isEmpty() && QFileInfo(QDir(dumps).filePath(report)).size() > 0,
           QStringLiteral("场景F：报告在日志目录的 dumps 下"));

    const QStringList lines = launcher.statusLines();
    expect(tally,
           lines.size() == 1 &&
               lines.at(0).split(QLatin1Char('\t')).last().contains(QStringLiteral("崩溃")),
           QStringLiteral("场景F：状态里的原因写明崩溃"));

    QFile runLog(QDir(logDir).filePath(QStringLiteral("arp_launcher_run_check.run.log")));
    QString content;
    if (runLog.open(QIODevice::ReadOnly)) {
        content = QString::fromUtf8(runLog.readAll());
    }
    expect(tally, content.contains(QStringLiteral("即将崩溃")),
           QStringLiteral("场景F：子进程按 ARP_LOG_DIR 写运行日志"));
}

// 场景 C：读取器兼容版本 1 的快照。本地服务端只回放一份固定的版本 1 文本。
void scenarioV1Compat(Tally *tally) {
    const QString socketName = QStringLiteral("arp_launcher_run_check_v1_%1_%2")
                                   .arg(QCoreApplication::applicationPid())
                                   .arg(QRandomGenerator::global()->generate());
    QLocalServer::removeServer(socketName);
    QLocalServer server;
    expect(tally, server.listen(socketName),
           QStringLiteral("场景C：监听套接字 ") + server.errorString());
    const QByteArray v1Snapshot = QByteArrayLiteral(
        "arp_launcher_status 1\n"
        "alpha\tready\t0\t10\t-\t-\n"
        "end\n");
    QObject::connect(&server, &QLocalServer::newConnection, [&server, v1Snapshot]() {
        while (server.hasPendingConnections()) {
            QLocalSocket *socket = server.nextPendingConnection();
            socket->write(v1Snapshot);
            socket->disconnectFromServer();
            QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
        }
    });

    std::atomic<bool> finished(false);
    bool readOk = false;
    QStringList lines;
    QString readError;
    std::thread client([&]() {
        readOk = arp::launcher::readStatus(socketName, 10000, &lines, &readError);
        finished = true;
    });
    waitUntil([&finished]() { return finished.load(); }, 20000);
    client.join();

    expect(tally, readOk && lines.size() == 1,
           QStringLiteral("场景C：读取版本 1 快照 ") + readError);
    if (readOk && lines.size() == 1) {
        const QStringList fields = lines.at(0).split(QLatin1Char('\t'));
        expect(tally,
               fields.size() == 7 && fields.at(0) == QStringLiteral("alpha") &&
                   fields.at(1) == QStringLiteral("ready") && fields.at(2) == QStringLiteral("-") &&
                   fields.at(3) == QStringLiteral("0") && fields.at(4) == QStringLiteral("10"),
               QStringLiteral("场景C：版本 1 的行补上进程号 '-'，统一成 7 个字段"));
    }
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    QCoreApplication app(argc, argv);
    arp::core::Cli cli("arp_launcher_run_check", "用法：arp_launcher_run_check");
    cli.addOption("child", true, "内部用：作为受管子进程运行，取值 steady 或 crash-after");
    cli.addOption("delay", true, "内部用：crash-after 在就绪后等待的毫秒数");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.has("child")) {
        if (cli.value("child") == kChildGraceful) {
            return runGracefulChild();
        }
        if (cli.value("child") == kChildCrlf) {
            return runCrlfChild();
        }
        const int delayMs = cli.has("delay") ? std::atoi(cli.value("delay").c_str()) : 0;
        if (cli.value("child") == kChildSegv) {
            return runSegvChild(delayMs);
        }
        return runChild(cli.value("child"), delayMs);
    }

    Tally tally = {0, 0};
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::cerr << "FAIL: 无法创建临时目录\n";
        return arp::core::kExitFailure;
    }
    scenarioOrderAndStop(&tally, QDir(dir.path()).filePath(QStringLiteral("order")));
    scenarioCrashAndFail(&tally, QDir(dir.path()).filePath(QStringLiteral("crash")));
    scenarioV1Compat(&tally);
    scenarioGracefulStop(&tally, QDir(dir.path()).filePath(QStringLiteral("graceful")));
    scenarioCrlfReady(&tally, QDir(dir.path()).filePath(QStringLiteral("crlf")));
    scenarioRealCrash(&tally, QDir(dir.path()).filePath(QStringLiteral("segv")));

    std::cout << "arp_launcher_run_check: 通过 " << tally.passed << " 项，失败 " << tally.failed
              << " 项\n";
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
