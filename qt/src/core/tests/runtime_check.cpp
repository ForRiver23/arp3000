// arp_core_runtime_check：产品程序运行支撑的自检（ctest core_runtime）。
//
//   轮换文件：单份上限、份数、轮换后内容接续。
//   运行日志：子进程装上运行日志后连发消息，行里有时间、级别、进程号，超限后轮换，份数不超。
//   崩溃报告：子进程按产品程序的方式启动（startProductRuntime，ARP_LOG_DIR 指向临时目录），
//     先发一条告警，再故意崩溃：空指针写、abort、未捕获的异常、qFatal。父进程核对：
//     崩溃退出；stderr 有崩溃说明；dumps/ 下有报告（Linux 是带信号和调用栈的文本，Windows 是
//     minidump）；latestCrashReport 找得到；运行日志里有崩溃前那条告警。
//   清理：每个程序只留最近几份报告，别的程序和不相干的文件不动。
//   日志目录规则：ARP_LOG_DIR 优先；报告名去掉扩展名并替换特殊字符。
//
// 临时目录用 QTemporaryDir，每次运行唯一（CLAUDE.md「自检隔离」）。支持 --help、--version。

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/resource.h>
#endif

#include <QByteArray>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>

#include "arp/core/cli.h"
#include "arp/core/crash_report.h"
#include "arp/core/process_stop.h"
#include "arp/core/product_runtime.h"
#include "arp/core/rotating_file.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"

namespace {

const char kProgram[] = "arp_core_runtime_check";
const int kChildTimeoutMs = 60000;

// 子进程运行日志的上限：小一点，几十行就能轮换几次。
const qint64 kChildLogMaxBytes = 400;
const int kChildLogFiles = 3;
const int kChildLogLines = 40;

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

QByteArray readAll(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// ---- 子进程 ----

int runLogChild(const QString &dir) {
    arp::core::installRunLog(dir, QStringLiteral("runlog"), kChildLogMaxBytes, kChildLogFiles);
    for (int i = 0; i < kChildLogLines; ++i) {
        qInfo("第 %d 行：运行日志轮换自检", i);
    }
    // 末尾带一个 ASCII 标记：Qt 5 在 Windows 上按本地代码页往 stderr 写消息，中文在那里会变样。
    qWarning("最后一行 last-line");
    return 0;
}

void crashNow(const std::string &mode) {
    if (mode == "segv") {
        // 指向 volatile：否则这次写入没人读，会被当作无用的存储优化掉。
        volatile int *volatile target = nullptr;
        *target = 42;
    } else if (mode == "abort") {
        std::abort();
    } else if (mode == "throw") {
        throw std::runtime_error("自检故意抛出的异常");
    } else if (mode == "fatal") {
        qFatal("自检故意发出的致命消息");
    } else if (mode == "concurrent-segv") {
        // 双线程同时触发崩溃：验证竞争进入崩溃处理器时不发生互锁或无限挂起。
        class CrashThread : public QThread {
        public:
            CrashThread(std::atomic<int> *ready, std::atomic<bool> *go)
                : m_ready(ready), m_go(go) {}

        protected:
            void run() override {
                ++(*m_ready);
                while (!m_go->load()) {
                    QThread::yieldCurrentThread();
                }
                volatile int *volatile bad = nullptr;
                *bad = 99;
            }

        private:
            std::atomic<int> *m_ready;
            std::atomic<bool> *m_go;
        };

        std::atomic<int> readyCount(0);
        std::atomic<bool> go(false);
        CrashThread t1(&readyCount, &go);
        CrashThread t2(&readyCount, &go);
        t1.start();
        t2.start();
        while (readyCount.load() < 2) {
            QThread::yieldCurrentThread();
        }
        go.store(true);
        t1.wait();
        t2.wait();
    }
}

volatile std::sig_atomic_t g_stopEventFlag = 0;

void onChildStopRequested() { g_stopEventFlag = 1; }

int runStopEventChild() {
    g_stopEventFlag = 0;
    arp::core::installStopHandler(&onChildStopRequested);
    std::cout << "STOP_READY\n" << std::flush;
    for (int i = 0; i < 500 && g_stopEventFlag == 0; ++i) {
        QThread::msleep(20);
    }
    if (g_stopEventFlag == 0) {
        return 2;
    }
    std::cout << "STOP_BYE\n" << std::flush;
    return 0;
}

int runCrashChild(const std::string &mode) {
#if !defined(_WIN32)
    // 不留 core 文件：自检只看崩溃报告。
    struct rlimit noCore;
    noCore.rlim_cur = 0;
    noCore.rlim_max = 0;
    setrlimit(RLIMIT_CORE, &noCore);
#endif
    arp::core::startProductRuntime();
    qWarning("即将崩溃：%s", mode.c_str());
    crashNow(mode);
    return 0;
}

// ---- 父进程 ----

struct ChildResult {
    bool finished;
    QProcess::ExitStatus status;
    int exitCode;
    QByteArray err;
};

ChildResult runChild(const QStringList &args, const QString &logDir) {
    QProcess process;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // Qt 5 在 Windows 上，进程没有控制台窗口时（CI 里）缺省把消息写给调试器、不写 stderr；
    // 这里要核对运行日志仍把消息转给原来的处理器，所以让原处理器照样写 stderr。
    env.insert(QStringLiteral("QT_FORCE_STDERR_LOGGING"), QStringLiteral("1"));
    if (logDir.isEmpty()) {
        env.remove(QStringLiteral("ARP_LOG_DIR"));
    } else {
        env.insert(QStringLiteral("ARP_LOG_DIR"), QDir::toNativeSeparators(logDir));
    }
    process.setProcessEnvironment(env);
    process.start(QCoreApplication::applicationFilePath(), args);
    ChildResult result;
    result.finished = process.waitForFinished(kChildTimeoutMs);
    if (!result.finished) {
        process.kill();
        process.waitForFinished(5000);
    }
    result.status = process.exitStatus();
    result.exitCode = process.exitCode();
    result.err = process.readAllStandardError();
    return result;
}

void checkRotatingFile(Tally *tally, const QString &dir) {
    const QString path = QDir(dir).filePath(QStringLiteral("rotate.log"));
    arp::core::RotatingFile file;
    QString error;
    expect(tally, file.open(path, 100, 2, &error), QStringLiteral("轮换文件：打开 ") + error);
    bool allWritten = true;
    for (int i = 0; i < 10; ++i) {
        allWritten =
            file.write(QByteArray("line ") + QByteArray::number(i) + QByteArray(22, '.') + '\n') &&
            allWritten;
    }
    file.close();
    expect(tally, allWritten, QStringLiteral("轮换文件：每次写入都成功"));
    expect(tally, QFileInfo(path).size() <= 100 && QFileInfo::exists(path + QStringLiteral(".1")),
           QStringLiteral("轮换文件：当前一份不超过上限，有 .1"));
    expect(tally, !QFileInfo::exists(path + QStringLiteral(".2")),
           QStringLiteral("轮换文件：份数为 2 时没有 .2"));
    expect(tally, readAll(path).contains("line 9"),
           QStringLiteral("轮换文件：最后一行在当前一份里"));

    // CORE-02 回归 1：当前尺寸 < maxBytes 但加上新写入 > maxBytes 时立即在本次写入前轮换，不超限写入。
    const QString exactPath = QDir(dir).filePath(QStringLiteral("exact_boundary.log"));
    expect(tally, file.open(exactPath, 100, 2, &error), QStringLiteral("CORE-02 边界：打开 ") + error);
    expect(tally, file.write(QByteArray(80, 'A')), QStringLiteral("CORE-02 边界：首段 80 字节写入"));
    expect(tally, file.write(QByteArray(30, 'B')), QStringLiteral("CORE-02 边界：次段 30 字节触发轮换"));
    file.close();
    expect(tally,
           QFileInfo(exactPath).size() == 30 &&
               QFileInfo(exactPath + QStringLiteral(".1")).size() == 80,
           QStringLiteral("CORE-02 边界：80+30>100 在写前精确轮换（当前 30B，.1 为 80B）"));

    // CORE-02 回归 2：打开已有超大文件（> maxBytes）后首次写入轮换一次，第二次短写入不再轮换。
    const QString largePath = QDir(dir).filePath(QStringLiteral("existing_large.log"));
    {
        QFile seed(largePath);
        expect(tally, seed.open(QIODevice::WriteOnly), QStringLiteral("CORE-02 已有大文件：预造文件"));
        seed.write(QByteArray(240, 'S'));
        seed.close();
    }
    expect(tally, file.open(largePath, 100, 2, &error),
           QStringLiteral("CORE-02 已有大文件：打开 ") + error);
    expect(tally, file.write(QByteArray("first\n")),
           QStringLiteral("CORE-02 已有大文件：首次短写"));
    expect(tally, file.write(QByteArray("second\n")),
           QStringLiteral("CORE-02 已有大文件：第二次短写"));
    file.close();
    expect(tally,
           QFileInfo(largePath + QStringLiteral(".1")).size() == 240 &&
               readAll(largePath) == QByteArray("first\nsecond\n"),
           QStringLiteral("CORE-02 已有大文件：只轮换一次，240B 在 .1，两次短写都在当前一份"));

    // CORE-02 回归 3：打开时记下的 m_size 已陈旧（别的进程已把文件清小），写入时按真实磁盘尺寸复核，
    // 不把刚变小的文件再改名成 .1（否则把上一份 .1 挤掉，连续二次轮换丢日志）。
    const QString stalePath = QDir(dir).filePath(QStringLiteral("stale_size.log"));
    {
        QFile seed(stalePath);
        seed.open(QIODevice::WriteOnly);
        seed.write(QByteArray(240, 'T'));
        seed.close();
    }
    expect(tally, file.open(stalePath, 100, 2, &error),
           QStringLiteral("CORE-02 陈旧尺寸：打开 ") + error);
    {
        QFile other(stalePath);
        expect(tally, other.open(QIODevice::WriteOnly | QIODevice::Truncate),
               QStringLiteral("CORE-02 陈旧尺寸：模拟别的进程清空当前一份"));
        other.close();
    }
    expect(tally, file.write(QByteArray("after-truncate\n")),
           QStringLiteral("CORE-02 陈旧尺寸：写入成功"));
    file.close();
    expect(tally,
           !QFileInfo::exists(stalePath + QStringLiteral(".1")) &&
               readAll(stalePath) == QByteArray("after-truncate\n"),
           QStringLiteral("CORE-02 陈旧尺寸：按真实尺寸不轮换，没有多出 .1"));

    // CORE-02 回归 3：Windows 下 .1 备份文件被其他句柄临时占用无法删除/改名时，回退原文件续写绝不丢日志；
    // 解除占用后下一次写入自动恢复正常轮换。
    const QString lockPath = QDir(dir).filePath(QStringLiteral("locked_backup.log"));
    expect(tally, file.open(lockPath, 50, 2, &error),
           QStringLiteral("CORE-02 占用恢复：打开 ") + error);
    expect(tally, file.write(QByteArray(40, '1') + '\n'),
           QStringLiteral("CORE-02 占用恢复：写满第 1 份"));
    expect(tally, file.write(QByteArray(40, '2') + '\n'),
           QStringLiteral("CORE-02 占用恢复：触发产生 .1 备份"));
    QFile blocker(lockPath + QStringLiteral(".1"));
    expect(tally, blocker.open(QIODevice::ReadOnly),
           QStringLiteral("CORE-02 占用恢复：只读占用 .1 备份"));
    const QByteArray keepLine("must-not-lose-while-locked\n");
    expect(tally, file.write(keepLine),
           QStringLiteral("CORE-02 占用恢复：备份被占期间写入仍成功"));
    blocker.close();
    const QByteArray afterUnlock("after-unlock\n");
    expect(tally, file.write(afterUnlock),
           QStringLiteral("CORE-02 占用恢复：释放占用后再次写入触发正常轮换"));
    file.close();
    const QByteArray combined = readAll(lockPath) + readAll(lockPath + QStringLiteral(".1"));
    expect(tally, combined.contains(keepLine) && combined.contains(afterUnlock),
           QStringLiteral("CORE-02 占用恢复：占用期间与恢复后的日志均完整保留"));
}

void checkRunLog(Tally *tally, const QString &dir) {
    const ChildResult child =
        runChild(QStringList() << QStringLiteral("--child") << QStringLiteral("log")
                               << QStringLiteral("--dir") << dir,
                 QString());
    expect(tally, child.finished && child.status == QProcess::NormalExit && child.exitCode == 0,
           QStringLiteral("运行日志：子进程正常结束"));
    const QString path = QDir(dir).filePath(QStringLiteral("runlog.run.log"));
    const QByteArray current = readAll(path);
    expect(tally, current.contains(" warning ") && current.contains("最后一行"),
           QStringLiteral("运行日志：最后一条告警在当前一份里"));
    const QRegularExpression line(
        QStringLiteral("^\\d{4}-\\d{2}-\\d{2}T\\d{2}:\\d{2}:\\d{2}\\.\\d{3} info \\d+ 第 \\d+ 行"),
        QRegularExpression::MultilineOption);
    expect(tally, line.match(QString::fromUtf8(readAll(path + QStringLiteral(".1")))).hasMatch(),
           QStringLiteral("运行日志：行里有时间、级别、进程号"));
    expect(tally,
           QFileInfo::exists(path + QStringLiteral(".2")) &&
               !QFileInfo::exists(path + QStringLiteral(".3")),
           QStringLiteral("运行日志：轮换后共 3 份"));
    expect(tally, QFileInfo(path).size() <= kChildLogMaxBytes,
           QStringLiteral("运行日志：当前一份不超过上限"));
    expect(tally, child.err.contains("last-line"), QStringLiteral("运行日志：消息仍送到 stderr"));
}

// 子进程崩溃退出时期望的退出码：Linux 是信号号，Windows 是异常码。
bool expectedCrashCode(const std::string &mode, int exitCode) {
    const bool isSegv = (mode == "segv" || mode == "concurrent-segv");
#if defined(_WIN32)
    const quint32 code = static_cast<quint32>(exitCode);
    return isSegv ? code == 0xC0000005u : code == 0xC0000409u;
#else
    return isSegv ? (exitCode == SIGSEGV || exitCode == 128 + SIGSEGV) : exitCode == SIGABRT;
#endif
}

void checkCrash(Tally *tally, const QString &root, const std::string &mode) {
    const QString name = QString::fromStdString(mode);
    const QString logDir = QDir(root).filePath(name);
    const QDateTime since = QDateTime::currentDateTime().addSecs(-2);
    const ChildResult child = runChild(QStringList() << QStringLiteral("--child") << name, logDir);
    expect(tally, child.finished && child.status == QProcess::CrashExit,
           QStringLiteral("崩溃 %1：子进程崩溃退出").arg(name));
    expect(tally, expectedCrashCode(mode, child.exitCode),
           QStringLiteral("崩溃 %1：退出码 %2").arg(name).arg(child.exitCode));
    expect(tally, child.err.contains("程序崩溃"),
           QStringLiteral("崩溃 %1：stderr 有崩溃说明").arg(name));

    const QString dumps = arp::core::crashReportDir(logDir);
    const QString report =
        arp::core::latestCrashReport(dumps, QString::fromLatin1(kProgram), since);
    expect(tally, !report.isEmpty(), QStringLiteral("崩溃 %1：dumps 下有报告").arg(name));
    const QByteArray content = readAll(QDir(dumps).filePath(report));
#if defined(_WIN32)
    expect(tally, content.startsWith("MDMP") && content.size() > 1024,
           QStringLiteral("崩溃 %1：报告是 minidump").arg(name));
#else
    const QByteArray signalName =
        (mode == "segv" || mode == "concurrent-segv") ? "SIGSEGV" : "SIGABRT";
    const int stackAt = content.indexOf("调用栈：\n");
    expect(tally, content.contains(signalName) && content.contains(QByteArray(kProgram) + ' '),
           QStringLiteral("崩溃 %1：报告里有信号和版本").arg(name));
    expect(tally, stackAt >= 0 && content.mid(stackAt).count('\n') >= 4,
           QStringLiteral("崩溃 %1：报告里有调用栈").arg(name));
#endif
    const QByteArray runLog =
        readAll(QDir(logDir).filePath(QString::fromLatin1(kProgram) + QStringLiteral(".run.log")));
    expect(tally, runLog.contains("即将崩溃：" + QByteArray(mode.c_str())),
           QStringLiteral("崩溃 %1：运行日志里有崩溃前的告警").arg(name));
    if (mode == "fatal") {
        expect(tally, runLog.contains(" fatal ") && runLog.contains("自检故意发出的致命消息"),
               QStringLiteral("崩溃 fatal：运行日志里有致命消息"));
    }
}

void touch(const QString &path, const QDateTime &when) {
    QFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write("x");
        file.flush();
        file.setFileTime(when, QFileDevice::FileModificationTime);
        file.close();
    }
}

void checkPrune(Tally *tally, const QString &dir) {
    QDir().mkpath(dir);
    const QString suffix = QString::fromUtf8(arp::core::crashReportSuffix().c_str());
    const QDateTime base = QDateTime::currentDateTime().addDays(-1);
    QStringList names;
    for (int i = 0; i < 8; ++i) {
        const QString fileName = QStringLiteral("arp_x-20261117-1000%1-1%2%3")
                                     .arg(i, 2, 10, QLatin1Char('0'))
                                     .arg(i)
                                     .arg(suffix);
        names.append(fileName);
        touch(QDir(dir).filePath(fileName), base.addSecs(60 * i));
    }
    const QString other = QStringLiteral("arp_xy-20261117-100000-1") + suffix;
    const QString unrelated = QStringLiteral("arp_x-notes") + suffix;
    touch(QDir(dir).filePath(other), base);
    touch(QDir(dir).filePath(unrelated), base);

    expect(tally, arp::core::latestCrashReport(dir, QStringLiteral("arp_x"), base) == names.at(7),
           QStringLiteral("清理：latestCrashReport 取最新一份"));
    expect(tally,
           arp::core::latestCrashReport(dir, QStringLiteral("arp_x"), base.addSecs(3600)).isEmpty(),
           QStringLiteral("清理：since 之后没有报告时返回空"));

    const int removed = arp::core::pruneCrashReports(dir, QStringLiteral("arp_x"), 5);
    bool newestKept = true;
    for (int i = 3; i < 8; ++i) {
        newestKept = newestKept && QFileInfo::exists(QDir(dir).filePath(names.at(i)));
    }
    bool oldestGone = true;
    for (int i = 0; i < 3; ++i) {
        oldestGone = oldestGone && !QFileInfo::exists(QDir(dir).filePath(names.at(i)));
    }
    expect(tally, removed == 3 && newestKept && oldestGone,
           QStringLiteral("清理：只留最近 5 份（删掉 %1 份）").arg(removed));
    expect(tally,
           QFileInfo::exists(QDir(dir).filePath(other)) &&
               QFileInfo::exists(QDir(dir).filePath(unrelated)),
           QStringLiteral("清理：别的程序和不相干的文件不动"));
}

void checkLogDirRules(Tally *tally, const QString &dir) {
    const QByteArray saved = qgetenv("ARP_LOG_DIR");
    qputenv("ARP_LOG_DIR", QDir::toNativeSeparators(dir).toUtf8());
    expect(tally, arp::core::productLogDir() == QDir::cleanPath(dir),
           QStringLiteral("日志目录：ARP_LOG_DIR 优先"));
    qunsetenv("ARP_LOG_DIR");
    QDir root = QFileInfo(QCoreApplication::applicationFilePath()).absoluteDir();
    const bool installLayout =
        root.cdUp() && QFileInfo(root.filePath(QStringLiteral("conf"))).isDir();
    if (!installLayout) {
        expect(tally, arp::core::productLogDir().isEmpty(),
               QStringLiteral("日志目录：构建树里不写文件"));
    }
    if (!saved.isEmpty()) {
        qputenv("ARP_LOG_DIR", saved);
    }
    expect(tally,
           arp::core::reportNameFor(QStringLiteral("/opt/x/arp_front")) ==
                   QStringLiteral("arp_front") &&
               arp::core::reportNameFor(QStringLiteral("C:/x/arp.front.exe")) ==
                   QStringLiteral("arp_front"),
           QStringLiteral("日志目录：报告名去掉扩展名并替换特殊字符"));
    const QByteArray savedProg = qgetenv("ARP_PROGRAM_NAME");
    qunsetenv("ARP_PROGRAM_NAME");
    expect(tally, arp::core::productName() == QString::fromLatin1(kProgram),
           QStringLiteral("日志目录：本进程的报告名"));
    qputenv("ARP_PROGRAM_NAME", "arp_front");
    expect(tally, arp::core::productName() == QStringLiteral("arp_front"),
           QStringLiteral("日志目录：ARP_PROGRAM_NAME 覆盖报告名"));
    if (savedProg.isEmpty()) {
        qunsetenv("ARP_PROGRAM_NAME");
    } else {
        qputenv("ARP_PROGRAM_NAME", savedProg);
    }
}

void checkDetachedGracefulStop(Tally *tally) {
    QProcess process;
    arp::core::prepareGracefulStop(&process);
#if defined(_WIN32)
    // 强制以无控制台 DETACHED_PROCESS 启动子进程，模拟 Windows 服务（Session 0 无控制台）环境。
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags &= ~static_cast<unsigned long>(CREATE_NEW_CONSOLE);
        args->flags |= DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP;
    });
#endif
    process.start(QCoreApplication::applicationFilePath(),
                  QStringList() << QStringLiteral("--child") << QStringLiteral("stop-event"));
    expect(tally, process.waitForStarted(5000), QStringLiteral("无控制台停止：子进程启动"));
    QByteArray out;
    while (!out.contains("STOP_READY") && process.state() == QProcess::Running) {
        if (!process.waitForReadyRead(5000)) {
            break;
        }
        out += process.readAllStandardOutput();
    }
    expect(tally, out.contains("STOP_READY"), QStringLiteral("无控制台停止：子进程已就绪"));
    const bool requested = arp::core::requestGracefulStop(&process);
    expect(tally, requested, QStringLiteral("无控制台停止：requestGracefulStop 发送成功"));
    const bool finished = process.waitForFinished(5000);
    if (!finished) {
        process.kill();
        process.waitForFinished(2000);
    }
    out += process.readAllStandardOutput();
    expect(tally,
           finished && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0 &&
               out.contains("STOP_BYE"),
           QStringLiteral("无控制台停止：子进程收到命名停止事件后优雅退出"));
}

}  // namespace

int main(int argc, char *argv[]) {
    arp::core::setupConsoleUtf8();
    arp::core::Cli cli(kProgram, "用法：arp_core_runtime_check");
    cli.addOption("child", true, "内部用：作为子进程运行，取值 log、segv、abort、throw、fatal");
    cli.addOption("dir", true, "内部用：--child log 的日志目录");
    int exitCode = arp::core::kExitOk;
    if (cli.parse(argc, argv, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }
    if (cli.has("child")) {
        if (cli.value("child") == "log") {
            return runLogChild(QString::fromUtf8(cli.value("dir").c_str()));
        }
        if (cli.value("child") == "stop-event") {
            return runStopEventChild();
        }
        return runCrashChild(cli.value("child"));
    }

    QCoreApplication app(argc, argv);
    QTemporaryDir dir;
    if (!dir.isValid()) {
        std::cerr << kProgram << ": 无法创建临时目录\n";
        return arp::core::kExitFailure;
    }
    Tally tally = {0, 0};
    checkRotatingFile(&tally, dir.path());
    checkRunLog(&tally, QDir(dir.path()).filePath(QStringLiteral("runlog")));
    const char *modes[] = {"segv", "abort", "throw", "fatal", "concurrent-segv"};
    for (const char *mode : modes) {
        checkCrash(&tally, QDir(dir.path()).filePath(QStringLiteral("crash")), mode);
    }
    checkPrune(&tally, QDir(dir.path()).filePath(QStringLiteral("prune")));
    checkLogDirRules(&tally, QDir(dir.path()).filePath(QStringLiteral("rules")));
    checkDetachedGracefulStop(&tally);

    std::cout << kProgram << ": 通过 " << tally.passed << " 项，失败 " << tally.failed << " 项"
              << std::endl;
    return tally.failed == 0 ? arp::core::kExitOk : arp::core::kExitFailure;
}
