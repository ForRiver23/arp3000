// arp_rtdbmng：实时库宿主进程。
// 按实例名建共享段并常驻。收到退出信号、Windows 控制台关闭事件，
// 或 --run-for-ms 到时，就释放段并退出。段名由实例名派生为 arp3000.<实例名>.rtdb，
// 本程序不写死站名。

#include "arp/rtdb/rtdb_mng.h"

#include "arp/core/build_info.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QRandomGenerator>
#include <QStringList>
#include <QThread>

#include <csignal>
#include <cstddef>
#include <cstdio>
#include <limits>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

const char kProgramName[] = "arp_rtdbmng";
const qlonglong kMaxCount = std::numeric_limits<int>::max();

// QCommandLineParser::showHelp 按本地编码写出，中文会乱码。这里自己按 UTF-8 写。
void printUtf8(FILE *stream, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

// 停止标志。信号处理函数只能写 sig_atomic_t，所以只置位，释放由主循环做。
volatile std::sig_atomic_t g_stop = 0;

#ifdef _WIN32
BOOL WINAPI onConsoleEvent(DWORD)
{
    // 控制台关闭、注销、系统关机都走这里。
    g_stop = 1;
    return TRUE;
}
#endif

void onSignal(int)
{
    g_stop = 1;
}

void installStopHandlers()
{
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
#endif
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
}

// 运行参数。段的容量和运行时长都由命令行给，不在程序里写死。
struct HostOptions {
    std::string instanceName;
    arp::rtdb::Capacity capacity;
    qlonglong runForMs;
};

void addHostOptions(QCommandLineParser *parser)
{
    parser->addOption(QCommandLineOption(
        QStringLiteral("instance"),
        QCoreApplication::translate("main", "实例名，只允许字母、数字、下划线和连字符，1 到 64 个字符"),
        QStringLiteral("name")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("analog"),
        QCoreApplication::translate("main", "遥测断面槽数，缺省 1024"),
        QStringLiteral("n"),
        QStringLiteral("1024")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("digital"),
        QCoreApplication::translate("main", "遥信断面槽数，缺省 1024"),
        QStringLiteral("n"),
        QStringLiteral("1024")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("yc-queue"),
        QCoreApplication::translate("main", "遥测队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("yx-queue"),
        QCoreApplication::translate("main", "遥信队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("soe-queue"),
        QCoreApplication::translate("main", "SOE 队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("command-queue"),
        QCoreApplication::translate("main", "命令队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("power"),
        QCoreApplication::translate("main", "遥脉断面槽数，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("control-result-queue"),
        QCoreApplication::translate("main", "遥控结果队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("control-down-queue"),
        QCoreApplication::translate("main", "遥控下行队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("ack-queue"),
        QCoreApplication::translate("main", "变位确认队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("ym-queue"),
        QCoreApplication::translate("main", "遥脉（累计量）队列深度，缺省 256"),
        QStringLiteral("n"),
        QStringLiteral("256")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("manual-queue"),
        QCoreApplication::translate("main", "人工操作（置数、封锁）队列深度，缺省 64"),
        QStringLiteral("n"),
        QStringLiteral("64")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("run-for-ms"),
        QCoreApplication::translate("main", "运行指定毫秒后退出，0 表示直到收到退出信号"),
        QStringLiteral("ms"),
        QStringLiteral("0")));
    parser->addOption(QCommandLineOption(
        QStringLiteral("instance-auto"),
        QCoreApplication::translate("main", "自动生成唯一实例名（进程号加随机后缀），与 --instance 二选一")));
}

// 进程号加随机后缀。同一台机器上多个 worktree 同时跑自检时不会撞名。
std::string makeAutoInstanceName()
{
    const quint32 suffix = QRandomGenerator::global()->generate();
    return QStringLiteral("rtdb_%1_%2")
        .arg(QCoreApplication::applicationPid())
        .arg(suffix, 8, 16, QLatin1Char('0'))
        .toStdString();
}

bool readCount(const QCommandLineParser &parser, const char *name, int *out)
{
    bool ok = false;
    const qlonglong value = parser.value(QString::fromLatin1(name)).toLongLong(&ok);
    if (!ok || value < 0 || value > kMaxCount) {
        std::fprintf(stderr, "%s: --%s needs an integer in [0, %lld]\n",
                     kProgramName, name, kMaxCount);
        return false;
    }
    *out = static_cast<int>(value);
    return true;
}

bool parseHostOptions(const QCommandLineParser &parser, HostOptions *options)
{
    // QString::toStdString 按 UTF-8 转换。实例名只允许 ASCII，所以段名也是 ASCII。
    const bool autoName = parser.isSet(QStringLiteral("instance-auto"));
    const bool namedInstance = parser.isSet(QStringLiteral("instance"));
    if (autoName && namedInstance) {
        std::fprintf(stderr, "%s: --instance and --instance-auto are exclusive\n", kProgramName);
        return false;
    }
    options->instanceName = autoName
        ? makeAutoInstanceName()
        : parser.value(QStringLiteral("instance")).toStdString();
    if (!arp::rtdb::RtdbMng::validInstanceName(options->instanceName)) {
        std::fprintf(stderr,
                     "%s: --instance is required (or --instance-auto), 1 to 64 of [A-Za-z0-9_-]\n",
                     kProgramName);
        return false;
    }
    if (!readCount(parser, "analog", &options->capacity.analogPoints)
        || !readCount(parser, "digital", &options->capacity.digitalPoints)
        || !readCount(parser, "yc-queue", &options->capacity.ycQueue)
        || !readCount(parser, "yx-queue", &options->capacity.yxQueue)
        || !readCount(parser, "soe-queue", &options->capacity.soeQueue)
        || !readCount(parser, "command-queue", &options->capacity.commandQueue)
        || !readCount(parser, "power", &options->capacity.powerPoints)
        || !readCount(parser, "control-result-queue", &options->capacity.controlResultQueue)
        || !readCount(parser, "control-down-queue", &options->capacity.controlDownQueue)
        || !readCount(parser, "ack-queue", &options->capacity.ackQueue)
        || !readCount(parser, "ym-queue", &options->capacity.ymQueue)
        || !readCount(parser, "manual-queue", &options->capacity.manualQueue)) {
        return false;
    }
    bool runOk = false;
    options->runForMs = parser.value(QStringLiteral("run-for-ms")).toLongLong(&runOk);
    if (!runOk || options->runForMs < 0) {
        std::fprintf(stderr, "%s: --run-for-ms needs an integer >= 0\n", kProgramName);
        return false;
    }
    return true;
}

// 建段、常驻、释放。返回进程退出码。
int runHost(const HostOptions &options)
{
    arp::rtdb::RtdbMng &db = arp::rtdb::RtdbMng::instance();
    const arp::rtdb::WriteStatus status =
        db.createShared(options.instanceName, options.capacity);
    if (status != arp::rtdb::kOk) {
        std::fprintf(stderr, "%s: create failed instance=%s status=%d\n",
                     kProgramName, options.instanceName.c_str(), static_cast<int>(status));
        return 1;
    }

    installStopHandlers();
    // 实际实例名打在就绪行之前，自检和脚本据此找到段。ARP_READY 是启动器约定的就绪行。
    std::printf("%s instance=%s bytes=%u\nARP_READY\n", kProgramName,
                options.instanceName.c_str(), static_cast<unsigned int>(db.sharedBytes()));
    std::fflush(stdout);

    QElapsedTimer clock;
    clock.start();
    while (!g_stop) {
        if (options.runForMs > 0 && clock.elapsed() >= options.runForMs) {
            break;
        }
        QCoreApplication::processEvents();
        QThread::msleep(20);
    }

    db.close();
    std::printf("%s released instance=%s\n", kProgramName, options.instanceName.c_str());
    std::fflush(stdout);
    return 0;
}

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));

    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "arp3000 实时库宿主进程：建共享段并常驻。"));
    parser.addHelpOption();
    // -v、--version：版本、提交号和编译时间（arp/core/build_info.h），不用 Qt 自带的版本输出。
    parser.addOption(QCommandLineOption(
        QStringList() << QStringLiteral("v") << QStringLiteral("version"),
        QCoreApplication::translate("main", "显示版本、提交号和编译时间并退出")));
    addHostOptions(&parser);
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 2;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        printUtf8(stdout, parser.helpText());
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        printUtf8(stdout, QString::fromStdString(arp::core::versionText(kProgramName)));
        return 0;
    }

    HostOptions options;
    if (!parseHostOptions(parser, &options)) {
        return 2;
    }
    return runHost(options);
}
