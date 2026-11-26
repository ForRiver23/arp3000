// arp_rtdb_term_check：宿主进程终止路径自检。返回 0 表示全部通过。
//
// 对 --host 指定的 arp_rtdbmng 做两轮：
//   1. 正常终止。Windows 上向它发 CTRL_BREAK（走它注册的控制台处理函数），其他平台发 SIGTERM。
//      要求：退出码 0，输出 released，段被释放（再附着得到 kNoSegment），同名可以重新创建。
//   2. 强制结束。对应 launcher 停止超时后的 kill。要求：段被系统回收，同名可以重新创建。
//   3. 宿主启动时附着方正在轮询（启动器同时拉起宿主和前置、scada）。一半轮次先放一个崩溃残留的键文件
//      （段已不在：强制结束后段被清掉、或重启后临时目录还在）。要求：宿主每次都建段成功，轮询方都附着上，
//      宿主正常退出后不留键文件。附着方由本程序的 --poll 子进程扮演，不停地附着。
// 每轮的实例名都是进程号加随机后缀，自检隔离。

#include "arp/core/service_launch.h"
#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRandomGenerator>
#include <QSharedMemory>
#include <QString>
#include <QStringList>
#include <QThread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <cstdio>
#include <string>
#include <vector>

namespace {

using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kNoSegment;
using arp::rtdb::kOk;

const char kProgramName[] = "arp_rtdb_term_check";
const char kProgramVersion[] = "2.01beta";
const int kStartTimeoutMs = 5000;
const int kExitTimeoutMs = 5000;
// 场景 3：缺省轮数（--race-rounds 可改）、每轮的轮询子进程数、轮询子进程最多等多久。
const int kStartRaceRounds = 16;
const int kStartRacePollers = 3;
const int kPollTimeoutMs = 8000;

int g_failed = 0;

void expectTrue(bool cond, const char *name)
{
    if (!cond) {
        std::fprintf(stderr, "%s: FAIL %s\n", kProgramName, name);
        g_failed += 1;
    }
}

void expectEq(long long actual, long long expected, const char *name)
{
    if (actual != expected) {
        std::fprintf(stderr, "%s: FAIL %s actual=%lld expected=%lld\n",
                     kProgramName, name, actual, expected);
        g_failed += 1;
    }
}

void expectStatus(WriteStatus actual, WriteStatus expected, const char *name)
{
    expectEq(static_cast<long long>(actual), static_cast<long long>(expected), name);
}

QString g_hostPath;
int g_raceRounds = kStartRaceRounds;

#ifdef _WIN32
// 向子进程发 CTRL_BREAK。子进程建在自己的进程组里（见 startHost），
// 本进程临时挂到它的控制台上发出事件，发完立即脱离，并忽略本进程收到的同一事件。
bool sendCtrlBreak(DWORD pid)
{
    FreeConsole();
    if (!AttachConsole(pid)) {
        return false;
    }
    SetConsoleCtrlHandler(nullptr, TRUE);
    const BOOL sent = GenerateConsoleCtrlEvent(CTRL_BREAK_EVENT, pid);
    FreeConsole();
    SetConsoleCtrlHandler(nullptr, FALSE);
    return sent != FALSE;
}
#endif

// 启动宿主。Windows 上建在独立进程组、不开窗口，才能只把 CTRL_BREAK 送给它。
bool startHost(QProcess *host, const QString &instance, int runForMs)
{
    host->setProcessChannelMode(QProcess::MergedChannels);
#ifdef _WIN32
    host->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
        args->flags |= CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW;
    });
#endif
    QStringList args;
    args << QStringLiteral("--instance") << instance;
    if (runForMs > 0) {
        args << QStringLiteral("--run-for-ms") << QString::number(runForMs);
    }
    QString program;
    QStringList launchArgs;
    arp::core::resolveServiceLaunch(g_hostPath, args, &program, &launchArgs);
    host->start(program, launchArgs);
    return host->waitForStarted(kStartTimeoutMs);
}

// 读宿主输出，直到出现 token 或超时。输出累积在 output 里。
bool waitForToken(QProcess *host, const QByteArray &token, QByteArray *output)
{
    QElapsedTimer clock;
    clock.start();
    while (!output->contains(token)) {
        if (clock.elapsed() > kStartTimeoutMs) {
            return false;
        }
        host->waitForReadyRead(50);
        *output += host->readAllStandardOutput();
        if (host->state() == QProcess::NotRunning) {
            *output += host->readAllStandardOutput();
            return output->contains(token);
        }
    }
    return true;
}

// 正常终止：Windows 发 CTRL_BREAK，其他平台发 SIGTERM。
bool stopGracefully(QProcess *host)
{
#ifdef _WIN32
    return sendCtrlBreak(static_cast<DWORD>(host->processId()));
#else
    host->terminate();
    return true;
#endif
}

// 用本进程附着一次，拿到段就立刻脱离。返回附着结果。
WriteStatus attachProbe(const std::string &name)
{
    RtdbMng &db = RtdbMng::instance();
    const WriteStatus status = db.attachShared(name);
    if (status == kOk) {
        db.close();
    }
    return status;
}

// 同名实例能否重新创建：起一个短命宿主，要求它正常退出并打印就绪行。
void expectRecreate(const QString &instance, const char *name)
{
    QProcess host;
    QByteArray output;
    expectTrue(startHost(&host, instance, 200), name);
    expectTrue(waitForToken(&host, QByteArrayLiteral("ARP_READY"), &output), name);
    expectTrue(host.waitForFinished(kExitTimeoutMs), name);
    expectEq(host.exitCode(), 0, name);
}

QString uniqueInstance(const char *tag)
{
    return QStringLiteral("term_%1_%2_%3")
        .arg(QString::fromLatin1(tag))
        .arg(QCoreApplication::applicationPid())
        .arg(QRandomGenerator::global()->generate(), 8, 16, QLatin1Char('0'));
}

void scenarioGraceful()
{
    const QString instance = uniqueInstance("graceful");
    const std::string name = instance.toStdString();
    QProcess host;
    QByteArray output;
    expectTrue(startHost(&host, instance, 0), "graceful: host starts");
    expectTrue(waitForToken(&host, QByteArrayLiteral("ARP_READY"), &output),
               "graceful: host reports ready");
    expectStatus(attachProbe(name), kOk, "graceful: running host segment is attachable");

    expectTrue(stopGracefully(&host), "graceful: stop signal sent");
    expectTrue(host.waitForFinished(kExitTimeoutMs), "graceful: host exits after the signal");
    output += host.readAllStandardOutput();
    expectEq(host.exitCode(), 0, "graceful: host exit code");
    expectTrue(output.contains("released"), "graceful: host released the segment");
    expectStatus(attachProbe(name), kNoSegment, "graceful: segment released");
    expectRecreate(instance, "graceful: same name can be created again");
}

void scenarioKilled()
{
    const QString instance = uniqueInstance("killed");
    const std::string name = instance.toStdString();
    QProcess host;
    QByteArray output;
    expectTrue(startHost(&host, instance, 0), "killed: host starts");
    expectTrue(waitForToken(&host, QByteArrayLiteral("ARP_READY"), &output),
               "killed: host reports ready");
    // 对应 launcher 停止超时后的 kill：宿主没有机会释放，段靠系统回收。
    host.kill();
    expectTrue(host.waitForFinished(kExitTimeoutMs), "killed: host is gone");
    expectStatus(attachProbe(name), kNoSegment, "killed: segment reclaimed by the system");
    expectRecreate(instance, "killed: same name can be created again");
}

// 场景 3 的轮询子进程：不停地附着（最坏情况），附着上就分离并返回 0，超时返回 2。
// 宿主建段与发布之间不得让附着方看到 kBadLayout，除 kNoSegment 外的错误直接失败（返回 3）。
int runPoller(const std::string &name)
{
    RtdbMng &db = RtdbMng::instance();
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < kPollTimeoutMs) {
        const WriteStatus status = db.attachShared(name);
        if (status == kOk) {
            db.close();
            return 0;
        }
        if (status != kNoSegment) {
            std::fprintf(stderr, "%s: poller got unexpected attach status=%d\n",
                         kProgramName, static_cast<int>(status));
            return 3;
        }
    }
    return 2;
}

// Qt 的键文件路径（Linux 上 System V 段的 ftok 键文件）。段名与 rtdb_mng.cpp 的 segmentName 一致。
QString keyFilePath(const QString &instance)
{
    QSharedMemory probe;
    probe.setKey(QStringLiteral("arp3000.%1.rtdb").arg(instance));
    return probe.nativeKey();
}

void scenarioStartRace()
{
    int hostFailures = 0;
    int pollerFailures = 0;
    for (int round = 0; round < g_raceRounds; ++round) {
        const QString instance = uniqueInstance("race");
        const bool staleKey = (round % 2) == 1;
#ifndef _WIN32
        if (staleKey) {
            QFile key(keyFilePath(instance));
            expectTrue(key.open(QIODevice::WriteOnly), "start race: stale key file planted");
        }
#endif
        std::vector<QProcess *> pollers;
        for (int i = 0; i < kStartRacePollers; ++i) {
            QProcess *poller = new QProcess;
            poller->setProcessChannelMode(QProcess::MergedChannels);
            poller->start(QCoreApplication::applicationFilePath(),
                          QStringList() << QStringLiteral("--poll") << instance);
            expectTrue(poller->waitForStarted(kStartTimeoutMs), "start race: poller starts");
            pollers.push_back(poller);
        }
        // 让轮询方先转起来，宿主在它们附着的间隙里建段。
        QThread::msleep(20 + static_cast<unsigned long>(round % 4) * 5);
        QProcess host;
        QByteArray output;
        expectTrue(startHost(&host, instance, 0), "start race: host starts");
        const bool ready = waitForToken(&host, QByteArrayLiteral("ARP_READY"), &output);
        if (!ready) {
            hostFailures += 1;
            std::fprintf(stderr, "%s: start race round %d (stale key %d) host output: %s\n",
                         kProgramName, round, staleKey ? 1 : 0, output.constData());
        }
        for (size_t i = 0; i < pollers.size(); ++i) {
            QProcess *poller = pollers[i];
            const bool finished = poller->waitForFinished(kPollTimeoutMs + kExitTimeoutMs);
            if (!finished) {
                poller->kill();
                poller->waitForFinished(kExitTimeoutMs);
            }
            if (!finished || poller->exitStatus() != QProcess::NormalExit
                || poller->exitCode() != 0) {
                pollerFailures += 1;
            }
            delete poller;
        }
        if (host.state() != QProcess::NotRunning) {
            stopGracefully(&host);
            expectTrue(host.waitForFinished(kExitTimeoutMs), "start race: host exits");
        }
#ifndef _WIN32
        expectTrue(!QFile::exists(keyFilePath(instance)), "start race: no key file left");
#endif
    }
    std::printf("%s: start race %d rounds x %d pollers: host failures %d, poller failures %d\n",
                kProgramName, g_raceRounds, kStartRacePollers, hostFailures, pollerFailures);
    expectEq(hostFailures, 0, "start race: host creates the segment every round");
    expectEq(pollerFailures, 0, "start race: every poller attaches");
}

void printUsage()
{
    std::printf("usage: arp_rtdb_term_check --host <arp_rtdbmng path> [options]\n");
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));
    QCoreApplication::setApplicationVersion(QString::fromLatin1(kProgramVersion));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "宿主进程终止路径自检：正常终止与强制结束后段都释放，同名可再建。"));
    parser.addHelpOption();
    parser.addVersionOption();
    QCommandLineOption hostOption(QStringLiteral("host"),
                                  QCoreApplication::translate("main", "arp_rtdbmng 的路径"),
                                  QStringLiteral("path"));
    parser.addOption(hostOption);
    QCommandLineOption pollOption(
        QStringLiteral("poll"),
        QCoreApplication::translate("main", "（自检内部用）轮询附着指定实例，附着上就退出"),
        QStringLiteral("instance"));
    parser.addOption(pollOption);
    QCommandLineOption roundsOption(
        QStringLiteral("race-rounds"),
        QCoreApplication::translate("main", "宿主启动与附着方轮询同时进行的轮数，缺省 16"),
        QStringLiteral("n"));
    parser.addOption(roundsOption);
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        const QByteArray text = parser.helpText().toUtf8();
        std::fwrite(text.constData(), 1, static_cast<std::size_t>(text.size()), stdout);
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        parser.showVersion();
    }
    if (parser.isSet(pollOption)) {
        return runPoller(parser.value(pollOption).toStdString());
    }
    if (!parser.isSet(hostOption)) {
        std::fprintf(stderr, "%s: --host is required\n", kProgramName);
        printUsage();
        return 2;
    }
    g_hostPath = parser.value(hostOption);
    if (parser.isSet(roundsOption)) {
        bool ok = false;
        g_raceRounds = parser.value(roundsOption).toInt(&ok);
        if (!ok || g_raceRounds < 0) {
            std::fprintf(stderr, "%s: --race-rounds needs an integer >= 0\n", kProgramName);
            return 2;
        }
    }

    scenarioGraceful();
    scenarioKilled();
    scenarioStartRace();
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}
