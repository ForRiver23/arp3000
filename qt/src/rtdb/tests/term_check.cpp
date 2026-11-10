// arp_rtdb_term_check：宿主进程终止路径自检。返回 0 表示全部通过。
//
// 对 --host 指定的 arp_rtdbmng 做两轮：
//   1. 正常终止。Windows 上向它发 CTRL_BREAK（走它注册的控制台处理函数），其他平台发 SIGTERM。
//      要求：退出码 0，输出 released，段被释放（再附着得到 kNoSegment），同名可以重新创建。
//   2. 强制结束。对应 launcher 停止超时后的 kill。要求：段被系统回收，同名可以重新创建。
// 每轮的实例名都是进程号加随机后缀，自检隔离。

#include "arp/rtdb/rtdb_mng.h"

#include <QByteArray>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QProcess>
#include <QRandomGenerator>
#include <QString>
#include <QStringList>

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

namespace {

using arp::rtdb::RtdbMng;
using arp::rtdb::WriteStatus;
using arp::rtdb::kNoSegment;
using arp::rtdb::kOk;

const char kProgramName[] = "arp_rtdb_term_check";
const char kProgramVersion[] = "2.01beta";
const int kStartTimeoutMs = 5000;
const int kExitTimeoutMs = 5000;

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
    host->start(g_hostPath, args);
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
    if (!parser.isSet(hostOption)) {
        std::fprintf(stderr, "%s: --host is required\n", kProgramName);
        printUsage();
        return 2;
    }
    g_hostPath = parser.value(hostOption);

    scenarioGraceful();
    scenarioKilled();
    if (g_failed == 0) {
        std::printf("%s ok\n", kProgramName);
        return 0;
    }
    std::fprintf(stderr, "%s failed %d\n", kProgramName, g_failed);
    return 1;
}
