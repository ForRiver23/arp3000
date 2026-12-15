#include "arp/launcher/launcher.h"

#include "arp/core/process_stop.h"
#include "arp/core/product_runtime.h"
#include "arp/core/rotating_file.h"

#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <cstring>

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace arp {
namespace launcher {
namespace {

const char kLauncherLogName[] = "arp_launcher.log";

// 子进程的进程号。Qt 5.15 的 processId() 在各平台都返回 qint64（Windows 上就是 PROCESS_INFORMATION
// 的 dwProcessId），这里只做一次显式转换。
qint64 pidOf(const QProcess *process) { return static_cast<qint64>(process->processId()); }

// 请求子进程优雅退出（之后的等待与 kill 由调用方负责）。做法见 arp/core/process_stop.h：
// Windows 上给子进程的进程组发 CTRL_BREAK_EVENT，没有控制台发不出去时回落到 terminate
// （Qt 对控制台程序的 terminate 基本无效，最终靠超时后的 kill）；其他平台即 SIGTERM。
void requestGracefulStop(QProcess *process) {
    if (!arp::core::requestGracefulStop(process)) {
        process->terminate();
    }
}

// 终止后的 kill 等待时间。kill 之后进程必然结束，这里只是防止永远阻塞。
const int kKillWaitMs = 5000;

// 找崩溃报告时，起点往前放宽的秒数：文件时间的精度（FAT 是 2 秒）与两边读时钟的先后。
const int kReportSlackSecs = 2;

#if defined(Q_OS_WIN)
QString hexCode(int exitCode) {
    return QString::number(static_cast<quint32>(exitCode), 16)
        .toUpper()
        .rightJustified(8, QLatin1Char('0'));
}
#endif

// 崩溃退出码的写法：事件里用 key=value，原因（状态查询里显示）用中文。
// Linux 上 QProcess 给的是终止信号号，Windows 上是异常码。
QString crashCodeField(int exitCode) {
#if defined(Q_OS_WIN)
    return QStringLiteral("code=0x") + hexCode(exitCode);
#else
    return QStringLiteral("signal=%1").arg(exitCode);
#endif
}

QString crashCodeText(int exitCode) {
#if defined(Q_OS_WIN)
    return QStringLiteral("代码 0x") + hexCode(exitCode);
#else
    return QStringLiteral("信号 %1").arg(exitCode);
#endif
}

}  // namespace

QString stateName(ProcessState state) {
    switch (state) {
        case ProcessState::Pending:
            return QStringLiteral("pending");
        case ProcessState::Starting:
            return QStringLiteral("starting");
        case ProcessState::Ready:
            return QStringLiteral("ready");
        case ProcessState::Restarting:
            return QStringLiteral("restarting");
        case ProcessState::Failed:
            return QStringLiteral("failed");
        case ProcessState::Stopped:
            return QStringLiteral("stopped");
        case ProcessState::Blocked:
            return QStringLiteral("blocked");
    }
    return QStringLiteral("unknown");
}

// Windows 作业对象守卫：确保 arp_launcher 自身异常崩溃或被强杀时由内核自动清理全部受管子进程，
// 防止孤儿进程持续占用实时库共享内存段与通讯端口；支持嵌套 Job 并对受限环境优雅降级。
struct Launcher::JobGuard {
#if defined(Q_OS_WIN)
    HANDLE handle;

    JobGuard() : handle(CreateJobObjectW(nullptr, nullptr)) {
        if (handle != nullptr) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
            std::memset(&info, 0, sizeof(info));
            info.BasicLimitInformation.LimitFlags =
                JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK;
            if (!SetInformationJobObject(handle, JobObjectExtendedLimitInformation, &info,
                                         static_cast<DWORD>(sizeof(info)))) {
                CloseHandle(handle);
                handle = nullptr;
            }
        }
    }

    ~JobGuard() {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }

    void attach(qint64 pid) const {
        if (handle == nullptr || pid <= 0) {
            return;
        }
        HANDLE proc =
            OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, static_cast<DWORD>(pid));
        if (proc == nullptr) {
            return;
        }
        AssignProcessToJobObject(handle, proc);
        CloseHandle(proc);
    }
#else
    void attach(qint64 pid) const { (void)pid; }
#endif
};

// 每个受管进程的运行时状态。QTimer 挂在 Launcher 下面，由 QObject 释放；日志文件随 Runtime 释放。
struct Launcher::Runtime {
    ProcessSpec spec;
    ProcessState state;
    QProcess *process;           // 最近一次拉起的进程；重启时换成新对象。
    QTimer *readyTimer;          // 存活 ready_ms 之后判定就绪。
    QTimer *restartTimer;        // 退避时间到了再拉起。
    std::unique_ptr<arp::core::RotatingFile> logFile;  // 每个进程一个日志文件，追加写，按大小轮换。
    QByteArray pendingOut;       // stdout 里还没凑成整行的部分。
    QByteArray pendingErr;       // stderr 里还没凑成整行的部分。
    QList<qint64> restartTimes;  // 窗口内每次重启的时刻。
    int restarts;                // 累计重启次数。
    int lastExit;                // 上一次退出码，启动失败记为 -1。
    bool hasExited;
    bool expectExit;  // 正在停止：这次退出是预期的，不计入重启。
    bool ready;
    qint64 startedAt;       // 本次拉起的时刻（毫秒，相对 m_clock）。
    QDateTime startedWall;  // 本次拉起的本机时间：崩溃后只认这之后生成的报告。
    QString reportName;     // 程序在崩溃报告文件名里的名字（reportNameFor）。
    QString reason;
};

Launcher::Launcher(const LauncherConfig &config, const QStringList &searchDirs, QObject *parent)
    : QObject(parent),
      m_config(config),
      m_searchDirs(searchDirs),
      m_started(false),
      m_stopping(false) {
    m_job.reset(new JobGuard);
    m_clock.start();
    for (int i = 0; i < m_config.processes.size(); ++i) {
        const QString name = m_config.processes.at(i).name;
        Runtime *rt = new Runtime;
        rt->spec = m_config.processes.at(i);
        rt->state = ProcessState::Pending;
        rt->process = nullptr;
        rt->readyTimer = new QTimer(this);
        rt->readyTimer->setSingleShot(true);
        rt->restartTimer = new QTimer(this);
        rt->restartTimer->setSingleShot(true);
        rt->restarts = 0;
        rt->lastExit = -1;
        rt->hasExited = false;
        rt->expectExit = false;
        rt->ready = false;
        rt->startedAt = 0;
        m_names.append(name);
        m_runtimes.insert(name, rt);

        connect(rt->readyTimer, &QTimer::timeout, this, [this, name]() {
            Runtime *r = runtime(name);
            if (r != nullptr) {
                markReady(r, QStringLiteral("存活满 ready_ms"));
            }
        });
        connect(rt->restartTimer, &QTimer::timeout, this, [this, name]() {
            Runtime *r = runtime(name);
            if (r != nullptr && r->state == ProcessState::Restarting && !m_stopping) {
                startProcess(r);
            }
        });
    }
}

Launcher::~Launcher() {
    stopAll();
    for (QMap<QString, Runtime *>::iterator it = m_runtimes.begin(); it != m_runtimes.end(); ++it) {
        delete it.value();
    }
}

Launcher::Runtime *Launcher::runtime(const QString &name) const {
    return m_runtimes.value(name, nullptr);
}

qint64 Launcher::nowMs() const { return m_clock.elapsed(); }

bool Launcher::start(QString *error) {
    if (m_started) {
        return true;
    }
    QStringList order;
    QString cycle;
    if (!startOrder(m_config, &order, &cycle)) {
        if (error != nullptr) {
            *error = QStringLiteral("依赖有环，无法排序的进程：%1").arg(cycle);
        }
        return false;
    }
    if (!QDir().mkpath(m_config.logDir)) {
        if (error != nullptr) {
            *error = QStringLiteral("无法创建日志目录 %1").arg(m_config.logDir);
        }
        return false;
    }
    m_launcherLog.reset(new arp::core::RotatingFile);
    if (!m_launcherLog->open(QDir(m_config.logDir).filePath(QLatin1String(kLauncherLogName)),
                             arp::core::kRunLogMaxBytes, arp::core::kRunLogFiles, error)) {
        m_launcherLog.reset();
        return false;
    }
    m_order = order;
    m_started = true;
    scheduleStart();
    return true;
}

void Launcher::addEvent(const QString &text) {
    const int kMaxMemoryEvents = 2000;
    if (m_events.size() >= kMaxMemoryEvents) {
        m_events.erase(m_events.begin(), m_events.begin() + (m_events.size() - kMaxMemoryEvents + 1));
    }
    m_events.append(text);
    writeLauncherLog(text);
    emit stateChanged();
}

void Launcher::writeLauncherLog(const QString &text) {
    if (!m_launcherLog || !m_launcherLog->isOpen()) {
        return;
    }
    const QByteArray line =
        QDateTime::currentDateTime().toString(Qt::ISODate).toLatin1() + ' ' + text.toUtf8() + '\n';
    m_launcherLog->write(line);
}

void Launcher::scheduleStart() {
    if (m_stopping) {
        return;
    }
    for (int i = 0; i < m_order.size(); ++i) {
        Runtime *rt = runtime(m_order.at(i));
        if (rt == nullptr || rt->state != ProcessState::Pending) {
            continue;
        }
        if (rt->spec.optional) {
            const bool missing =
                !rt->spec.module.isEmpty()
                    ? (resolveProgram(serviceHostProgram(), m_searchDirs).isEmpty() ||
                       resolveModule(rt->spec.module, m_searchDirs).isEmpty())
                    : resolveProgram(rt->spec.program, m_searchDirs).isEmpty();
            if (missing) {
                // 可选程序或插件没有安装：不重试，标为 blocked，依赖它的进程也不启动。
                const QString target =
                    !rt->spec.module.isEmpty() ? rt->spec.module : rt->spec.program;
                rt->state = ProcessState::Blocked;
                rt->reason = QStringLiteral("可选程序 %1 未安装").arg(target);
                addEvent(QStringLiteral("blocked %1 %2").arg(rt->spec.name, rt->reason));
                continue;
            }
        }
        QString blockedBy;
        bool depsReady = true;
        for (int d = 0; d < rt->spec.dependsOn.size(); ++d) {
            const QString dep = rt->spec.dependsOn.at(d);
            const Runtime *depRuntime = runtime(dep);
            if (depRuntime == nullptr || depRuntime->state == ProcessState::Failed ||
                depRuntime->state == ProcessState::Blocked) {
                blockedBy = dep;
                break;
            }
            if (depRuntime->state != ProcessState::Ready) {
                depsReady = false;
            }
        }
        if (!blockedBy.isEmpty()) {
            rt->state = ProcessState::Blocked;
            rt->reason = QStringLiteral("上游 %1 不可用").arg(blockedBy);
            addEvent(QStringLiteral("blocked %1 %2").arg(rt->spec.name, rt->reason));
            continue;
        }
        if (depsReady) {
            startProcess(rt);
        }
    }
}

void Launcher::startProcess(Runtime *rt) {
    const QString name = rt->spec.name;
    rt->restartTimer->stop();
    rt->readyTimer->stop();

    if (!rt->logFile) {
        rt->logFile.reset(new arp::core::RotatingFile);
        if (!rt->logFile->open(QDir(m_config.logDir).filePath(name + QStringLiteral(".log")),
                               arp::core::kRunLogMaxBytes, arp::core::kRunLogFiles, nullptr)) {
            rt->logFile.reset();
        }
    }

    QString program;
    QStringList launchArgs;
    if (!rt->spec.module.isEmpty()) {
        program = resolveProgram(serviceHostProgram(), m_searchDirs);
        if (program.isEmpty()) {
            handleFailure(rt, QStringLiteral("找不到服务宿主 %1").arg(serviceHostProgram()));
            return;
        }
        const QString modulePath = resolveModule(rt->spec.module, m_searchDirs);
        if (modulePath.isEmpty()) {
            handleFailure(rt, QStringLiteral("找不到服务插件 %1").arg(rt->spec.module));
            return;
        }
        launchArgs << QStringLiteral("--module") << modulePath << QStringLiteral("--name") << name
                   << QStringLiteral("--");
        launchArgs += rt->spec.args;
    } else {
        program = resolveProgram(rt->spec.program, m_searchDirs);
        if (program.isEmpty()) {
            handleFailure(rt, QStringLiteral("找不到程序 %1").arg(rt->spec.program));
            return;
        }
        launchArgs = rt->spec.args;
    }

    if (rt->process != nullptr) {
        rt->process->deleteLater();
    }
    QProcess *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::SeparateChannels);
    // 每个回调都核对 process 还是不是当前这一次拉起的进程，旧进程的信号一律忽略。
    connect(process, &QProcess::readyReadStandardOutput, this, [this, name, process]() {
        Runtime *r = runtime(name);
        if (r != nullptr && r->process == process) {
            readOutput(r, false);
        }
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, name, process]() {
        Runtime *r = runtime(name);
        if (r != nullptr && r->process == process) {
            readOutput(r, true);
        }
    });
    connect(process,
            static_cast<void (QProcess::*)(int, QProcess::ExitStatus)>(&QProcess::finished), this,
            [this, name, process](int exitCode, QProcess::ExitStatus status) {
                Runtime *r = runtime(name);
                if (r != nullptr && r->process == process) {
                    onExited(r, exitCode, status == QProcess::CrashExit, false);
                }
            });
    // 启动失败时 QProcess 不发 finished，只发 errorOccurred。
    connect(process, &QProcess::errorOccurred, this,
            [this, name, process](QProcess::ProcessError error) {
                Runtime *r = runtime(name);
                if (error == QProcess::FailedToStart && r != nullptr && r->process == process) {
                    onExited(r, -1, false, true);
                }
            });

    rt->process = process;
    rt->expectExit = false;
    rt->ready = false;
    rt->pendingOut.clear();
    rt->pendingErr.clear();
    rt->startedAt = nowMs();
    rt->startedWall = QDateTime::currentDateTime();
    rt->reportName =
        !rt->spec.module.isEmpty() ? arp::core::reportNameFor(name) : arp::core::reportNameFor(program);
    rt->state = ProcessState::Starting;
    rt->reason.clear();
    rt->readyTimer->start(rt->spec.readyMs);
    addEvent(QStringLiteral("start %1").arg(name));
    // 子进程放进新的进程组，有控制台时共享本进程的控制台，停止时才能只给它发 CTRL_BREAK
    // （arp/core/process_stop.h）。作为 Windows 服务运行时没有控制台，子进程也不弹窗口。
    arp::core::prepareGracefulStop(process);
    if (!m_config.workDir.isEmpty()) {
        process->setWorkingDirectory(m_config.workDir);
    }
    // 产品程序按 ARP_LOG_DIR 写运行日志和崩溃报告，与本进程的日志放在一处；
    // 插件模式同时传入 ARP_PROGRAM_NAME，确保日志与 dump 文件仍按模块段名区分。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("ARP_LOG_DIR"), QDir::toNativeSeparators(m_config.logDir));
    if (!rt->spec.module.isEmpty()) {
        environment.insert(QStringLiteral("ARP_PROGRAM_NAME"), name);
    }
    process->setProcessEnvironment(environment);
    process->start(program, launchArgs);
    if (m_job && pidOf(process) > 0) {
        m_job->attach(pidOf(process));
    }
}

void Launcher::readOutput(Runtime *rt, bool fromStderr) {
    if (rt->process == nullptr) {
        return;
    }
    const QByteArray chunk =
        fromStderr ? rt->process->readAllStandardError() : rt->process->readAllStandardOutput();
    QByteArray &pending = fromStderr ? rt->pendingErr : rt->pendingOut;
    pending.append(chunk);
    int newline = pending.indexOf('\n');
    while (newline >= 0) {
        QByteArray line = pending.left(newline);
        pending.remove(0, newline + 1);
        // 去掉行尾所有的 \r：Windows 上子进程的 stdout 是文本模式，LF 会变成 CRLF，
        // 而文本模式下 "\n" 之前再输出 "\r" 时还会变成 "\r\r\n"。两种行尾都按同一行处理。
        while (line.endsWith('\r')) {
            line.chop(1);
        }
        writeProcessLine(rt, line);
        if (!fromStderr && !rt->ready && rt->state == ProcessState::Starting &&
            !rt->spec.readyText.isEmpty() && QString::fromUtf8(line).contains(rt->spec.readyText)) {
            markReady(rt, QStringLiteral("收到就绪行"));
        }
        newline = pending.indexOf('\n');
    }
    const int kMaxPendingLineBytes = 64 * 1024;
    if (pending.size() > kMaxPendingLineBytes) {
        // 防止子进程持续输出无换行字节导致内存无限增长：超过单行上限时先刷盘截断。
        writeProcessLine(rt, pending);
        pending.clear();
    }
}

void Launcher::drainOutput(Runtime *rt) {
    readOutput(rt, false);
    readOutput(rt, true);
    if (!rt->pendingOut.isEmpty()) {
        writeProcessLine(rt, rt->pendingOut);
        rt->pendingOut.clear();
    }
    if (!rt->pendingErr.isEmpty()) {
        writeProcessLine(rt, rt->pendingErr);
        rt->pendingErr.clear();
    }
}

void Launcher::writeProcessLine(Runtime *rt, const QByteArray &line) {
    if (!rt->logFile || !rt->logFile->isOpen()) {
        return;
    }
    const QByteArray stamp = QDateTime::currentDateTime().toString(Qt::ISODate).toLatin1();
    rt->logFile->write(stamp + ' ' + line + '\n');
}

void Launcher::markReady(Runtime *rt, const QString &why) {
    if (rt->state != ProcessState::Starting) {
        return;
    }
    rt->ready = true;
    rt->state = ProcessState::Ready;
    rt->reason = why;
    rt->readyTimer->stop();
    addEvent(QStringLiteral("ready %1").arg(rt->spec.name));
    scheduleStart();
}

void Launcher::onExited(Runtime *rt, int exitCode, bool crashed, bool failedToStart) {
    rt->readyTimer->stop();
    drainOutput(rt);
    rt->hasExited = true;
    rt->lastExit = failedToStart ? -1 : exitCode;
    rt->ready = false;
    if (rt->expectExit || m_stopping) {
        // 预期的退出：状态由发起停止的一方设置，这里不改。
        return;
    }
    const QString name = rt->spec.name;
    if (failedToStart) {
        addEvent(QStringLiteral("exit %1 failed-to-start").arg(name));
        handleFailure(rt, QStringLiteral("启动失败"));
    } else if (crashed) {
        const QString report =
            arp::core::latestCrashReport(arp::core::crashReportDir(m_config.logDir), rt->reportName,
                                         rt->startedWall.addSecs(-kReportSlackSecs));
        QString event = QStringLiteral("crash %1 %2").arg(name, crashCodeField(exitCode));
        QString reason = QStringLiteral("崩溃（%1）").arg(crashCodeText(exitCode));
        if (!report.isEmpty()) {
            event += QStringLiteral(" report=") + report;
            reason += QStringLiteral("，报告 ") + report;
        }
        addEvent(event);
        handleFailure(rt, reason);
    } else {
        addEvent(QStringLiteral("exit %1 %2").arg(name).arg(exitCode));
        handleFailure(rt, QStringLiteral("退出码 %1").arg(exitCode));
    }
}

void Launcher::handleFailure(Runtime *rt, const QString &reason) {
    const qint64 now = nowMs();
    QList<qint64> recent;
    for (int i = 0; i < rt->restartTimes.size(); ++i) {
        if (now - rt->restartTimes.at(i) < m_config.restartWindowMs) {
            recent.append(rt->restartTimes.at(i));
        }
    }
    rt->restartTimes = recent;
    const QString name = rt->spec.name;

    if (rt->restartTimes.size() >= rt->spec.restartLimit) {
        rt->state = ProcessState::Failed;
        rt->reason = QStringLiteral("窗口内重启超过 %1 次，最后原因：%2")
                         .arg(rt->spec.restartLimit)
                         .arg(reason);
        addEvent(QStringLiteral("failed %1").arg(name));
        stopDependents(name, QStringLiteral("上游 %1 失败").arg(name));
        scheduleStart();
        return;
    }

    // 退避：第 n+1 次重启等 base * 2^n，不超过 max；用 64 位算术避免有符号 int 溢出。
    qint64 delay = m_config.backoffBaseMs;
    const qint64 maxDelay = m_config.backoffMaxMs;
    for (int i = 0; i < rt->restartTimes.size() && delay < maxDelay; ++i) {
        if (delay > maxDelay / 2) {
            delay = maxDelay;
            break;
        }
        delay *= 2;
    }
    if (delay > maxDelay) {
        delay = maxDelay;
    }
    rt->restartTimes.append(now);
    ++rt->restarts;
    rt->state = ProcessState::Restarting;
    rt->reason = reason;
    rt->restartTimer->start(static_cast<int>(delay));
    addEvent(QStringLiteral("restart %1 delay=%2").arg(name).arg(delay));
}

void Launcher::stopDependents(const QString &name, const QString &reason) {
    QStringList affected;
    affected.append(name);
    bool grew = true;
    while (grew) {
        grew = false;
        for (int i = 0; i < m_order.size(); ++i) {
            const QString candidate = m_order.at(i);
            if (affected.contains(candidate)) {
                continue;
            }
            const Runtime *rt = runtime(candidate);
            if (rt == nullptr || !rt->spec.autostart) {
                continue;
            }
            for (int d = 0; d < rt->spec.dependsOn.size(); ++d) {
                if (affected.contains(rt->spec.dependsOn.at(d))) {
                    affected.append(candidate);
                    grew = true;
                    break;
                }
            }
        }
    }
    // 按拓扑启动顺序 m_order 逆序停掉下游受影响且当前活跃/待重启的受管进程；
    // 未启动的 Pending 自启项由随后的 scheduleStart() 标为 Blocked，非自启项与已失败项保持不变。
    for (int i = m_order.size() - 1; i >= 0; --i) {
        const QString candidate = m_order.at(i);
        if (candidate == name || !affected.contains(candidate)) {
            continue;
        }
        Runtime *rt = runtime(candidate);
        if (rt == nullptr) {
            continue;
        }
        if (rt->state != ProcessState::Starting && rt->state != ProcessState::Ready &&
            rt->state != ProcessState::Restarting) {
            continue;
        }
        haltProcess(rt, ProcessState::Blocked, reason);
    }
}

void Launcher::terminateProcess(Runtime *rt) {
    rt->expectExit = true;
    QProcess *process = rt->process;
    if (process == nullptr || process->state() == QProcess::NotRunning) {
        return;
    }
    requestGracefulStop(process);
    if (!process->waitForFinished(m_config.stopTimeoutMs)) {
        process->kill();
        process->waitForFinished(kKillWaitMs);
    }
    drainOutput(rt);
}

void Launcher::haltProcess(Runtime *rt, ProcessState next, const QString &reason) {
    rt->restartTimer->stop();
    rt->readyTimer->stop();
    terminateProcess(rt);
    rt->state = next;
    rt->reason = reason;
    addEvent(QStringLiteral("%1 %2 %3").arg(stateName(next), rt->spec.name, reason));
}

void Launcher::stopAll() {
    m_stopping = true;
    // 逆序：先停下游，最后停上游。
    for (int i = m_order.size() - 1; i >= 0; --i) {
        Runtime *rt = runtime(m_order.at(i));
        if (rt == nullptr) {
            continue;
        }
        if (rt->state != ProcessState::Starting && rt->state != ProcessState::Ready &&
            rt->state != ProcessState::Restarting) {
            continue;
        }
        rt->restartTimer->stop();
        rt->readyTimer->stop();
        terminateProcess(rt);
        rt->state = ProcessState::Stopped;
        rt->reason = QStringLiteral("已停止");
        addEvent(QStringLiteral("stopped %1").arg(rt->spec.name));
    }
}

QStringList Launcher::statusLines() const {
    QStringList lines;
    const qint64 now = nowMs();
    for (int i = 0; i < m_names.size(); ++i) {
        const Runtime *rt = runtime(m_names.at(i));
        const bool running =
            rt->state == ProcessState::Starting || rt->state == ProcessState::Ready;
        const qint64 uptime = running ? now - rt->startedAt : 0;
        const bool hasProcess =
            running && rt->process != nullptr && rt->process->state() != QProcess::NotRunning;
        QStringList fields;
        fields << rt->spec.name << stateName(rt->state)
               << (hasProcess ? QString::number(pidOf(rt->process)) : QStringLiteral("-"))
               << QString::number(rt->restarts) << QString::number(uptime)
               << (rt->hasExited ? QString::number(rt->lastExit) : QStringLiteral("-"))
               << (rt->reason.isEmpty() ? QStringLiteral("-") : rt->reason);
        lines.append(fields.join(QStringLiteral("\t")));
    }
    return lines;
}

QStringList Launcher::events() const { return m_events; }

ProcessState Launcher::state(const QString &name) const {
    const Runtime *rt = runtime(name);
    return rt == nullptr ? ProcessState::Pending : rt->state;
}

}  // namespace launcher
}  // namespace arp
