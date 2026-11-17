// arp_rtcalc：实时计算进程，对应 NS3000 的 cal_analysis。附着实时库，按周期求计算量，结果写回计算点。
// 收到退出信号或 --run-for-ms 到时收尾退出。实例名与数据库配置都由命令行给，不写死站名。

#include "calc_process.h"

#include "arp/core/build_info.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QStringList>

#include <csignal>
#include <cstdio>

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

const char kProgramName[] = "arp_rtcalc";

#ifdef _WIN32
BOOL WINAPI onConsoleEvent(DWORD)
{
    arp::scada::CalcProcess::requestStop();
    return TRUE;
}
#endif

void onSignal(int)
{
    arp::scada::CalcProcess::requestStop();
}

void installStopHandlers()
{
#ifdef _WIN32
    SetConsoleCtrlHandler(onConsoleEvent, TRUE);
#endif
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
}

// QCommandLineParser::showHelp 按本地编码写出，中文会乱码。这里自己按 UTF-8 写。
void printUtf8(FILE *stream, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

}  // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "arp3000 实时计算进程：按周期求计算量，结果写回实时库的计算点。"));
    parser.addHelpOption();
    // -v、--version：版本、提交号和编译时间（arp/core/build_info.h），不用 Qt 自带的版本输出。
    parser.addOption(QCommandLineOption(
        QStringList() << QStringLiteral("v") << QStringLiteral("version"),
        QCoreApplication::translate("main", "显示版本、提交号和编译时间并退出")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("instance"),
        QCoreApplication::translate("main", "要附着的实时库实例名（与 arp_rtdbmng 一致）"),
        QStringLiteral("name")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("db-config"),
        QCoreApplication::translate("main", "数据库连接配置文件（ini），口令只从环境变量读取"),
        QStringLiteral("file")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("period-ms"),
        QCoreApplication::translate("main", "计算周期（毫秒），缺省 1000"),
        QStringLiteral("ms"),
        QStringLiteral("1000")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("memory-mb"),
        QCoreApplication::translate("main", "计算引擎的内存上限（MB），缺省 256"),
        QStringLiteral("mb"),
        QStringLiteral("256")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("expression-syntax"),
        QCoreApplication::translate("main", "库里表达式的写法：lua（缺省）或 ns3000"),
        QStringLiteral("name"),
        QStringLiteral("lua")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("run-for-ms"),
        QCoreApplication::translate("main", "运行指定毫秒后退出，0 表示直到收到退出信号"),
        QStringLiteral("ms"),
        QStringLiteral("0")));
    if (!parser.parse(QCoreApplication::arguments())) {
        const QByteArray text = parser.errorText().toUtf8();
        std::fprintf(stderr, "%s: %s\n", kProgramName, text.constData());
        return 1;
    }
    if (parser.isSet(QStringLiteral("help"))) {
        printUtf8(stdout, parser.helpText());
        return 0;
    }
    if (parser.isSet(QStringLiteral("version"))) {
        printUtf8(stdout, QString::fromStdString(arp::core::versionText(kProgramName)));
        return 0;
    }

    arp::scada::CalcOptions options;
    options.instance = parser.value(QStringLiteral("instance"));
    options.dbConfigPath = parser.value(QStringLiteral("db-config"));
    bool periodOk = false;
    options.periodMs = parser.value(QStringLiteral("period-ms")).toInt(&periodOk);
    bool memoryOk = false;
    options.memoryMb = parser.value(QStringLiteral("memory-mb")).toInt(&memoryOk);
    bool runOk = false;
    options.runForMs = parser.value(QStringLiteral("run-for-ms")).toLongLong(&runOk);
    const QString syntax = parser.value(QStringLiteral("expression-syntax"));
    if (!arp::scada::parseExpressionSyntax(syntax, &options.syntax)) {
        std::fprintf(stderr, "%s: --expression-syntax must be lua or ns3000\n", kProgramName);
        return 1;
    }
    if (options.instance.isEmpty() || options.dbConfigPath.isEmpty() || !periodOk
        || options.periodMs <= 0 || !memoryOk || options.memoryMb < 1 || options.memoryMb > 65536
        || !runOk || options.runForMs < 0) {
        std::fprintf(stderr,
                     "%s: --instance and --db-config are required, --period-ms needs an integer "
                     "> 0, --memory-mb 1 to 65536, --run-for-ms an integer >= 0\n",
                     kProgramName);
        return 1;
    }

    installStopHandlers();
    arp::scada::CalcProcess process(options);
    return process.run();
}
