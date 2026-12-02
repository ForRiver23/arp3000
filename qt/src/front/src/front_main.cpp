// arp_front：前置进程。按端口配置驱动规约，结果写入共享实时库。
// 命令行约定见 arp_core 的 Cli：--instance 实时库实例名（必填）、--config 本机配置、
// --db arp_db 配置文件（给出时端口配置从数据库装载，运行中按库的配置版本按端口重装）、
// --run-for-ms 运行时长（0 为一直运行）、
// --help、--version。

#include "arp/core/cli.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/text.h"
#include "arp/front/config_port_source.h"
#include "arp/front/front_log.h"
#include "arp/front/front_runtime.h"
#include "arp/front/ini_port_config_source.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QStringList>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>

#include <cstdio>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace {

const char kProgramName[] = "arp_front";

// 帮助和版本按 UTF-8 写出。
void printUtf8(FILE *stream, const QString &text)
{
    QTextStream out(stream);
    out.setCodec("UTF-8");
    out << text;
    out.flush();
}

// 命令行错误按「程序名: 内容」格式写到 stderr。
void printCliError(const QString &text)
{
    printUtf8(stderr, QString::fromLatin1(kProgramName) + QStringLiteral(": ") + text + QStringLiteral("\n"));
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    std::vector<std::string> args;
    for (int i = 0; i < argc; ++i) {
        args.push_back(argv[i] != nullptr ? std::string(argv[i]) : std::string());
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
#ifdef _WIN32
    // 标准输出按二进制写出，换行就是 LF。文本模式下 CRT 会把 LF 改成 CRLF，launcher 按行读取会多出 CR。
    _setmode(_fileno(stdout), _O_BINARY);
#endif

    // 版本号取自统一版本来源 arp/core/version.h（Cli 两参数形式）。
    arp::core::Cli cli(kProgramName, "用法：arp_front [选项]");
    cli.addOption("instance", true, "实时库实例名，必填。");
    cli.addOption("config", true, "本机配置文件（不用数据库时）。缺省 conf/front.ini。");
    cli.addOption("db", true, "arp_db 配置文件。给出时端口配置从数据库装载。");
    cli.addOption("run-for-ms", true, "运行这么多毫秒后退出，0 为一直运行。缺省 0。");
    cli.addOption("redundant", false, "双机冗余模式：角色未定或租约过期时保持备机待命，不连外设与调度。");
    cli.addOption("audit-log-dir", true,
                  "控制原始报文审计落盘目录（按日写 JSONL）。未指定时若设了环境变量 ARP_LOG_DIR 则使用该目录。");

    int exitCode = arp::core::kExitOk;
    if (cli.parse(args, &exitCode) == arp::core::CliAction::Exit) {
        return exitCode;
    }

    const QString instance = QString::fromStdString(cli.value("instance"));
    if (instance.isEmpty()) {
        printCliError(QStringLiteral("--instance 必填"));
        return arp::core::kExitUsage;
    }
    bool runOk = false;
    const QString runText = cli.has("run-for-ms") ? QString::fromStdString(cli.value("run-for-ms"))
                                                  : QStringLiteral("0");
    const qint64 runForMs = runText.toLongLong(&runOk);
    if (!runOk || runForMs < 0) {
        printCliError(QStringLiteral("--run-for-ms 需要不小于 0 的整数"));
        return arp::core::kExitUsage;
    }

    const QString dbIni = QString::fromStdString(cli.value("db"));
    const QString configIni = cli.has("config") ? QString::fromStdString(cli.value("config"))
                                                : QStringLiteral("conf/front.ini");
    arp::front::IniPortConfigSource iniSource(configIni);
    arp::front::ConfigPortSource dbSource(dbIni);
    const bool fromDb = !dbIni.isEmpty();
    // 从数据库装载时，表里没有的本机键（IEC 104 的隔离方式、周期、时基，调度通道的置数标识等）从 front.ini 叠加。
    arp::front::LocalKeyOverlaySource overlaySource(dbSource, configIni);
    const arp::front::PortConfigSource& source =
        fromDb ? static_cast<const arp::front::PortConfigSource&>(overlaySource)
               : static_cast<const arp::front::PortConfigSource&>(iniSource);

    arp::front::FrontRuntime runtime;
    if (cli.has("redundant")) {
        runtime.setRedundantMode(true);
    }
    const QString auditDir = cli.has("audit-log-dir")
                                 ? QString::fromStdString(cli.value("audit-log-dir"))
                                 : qEnvironmentVariable("ARP_LOG_DIR");
    if (!auditDir.isEmpty()) {
        runtime.setAuditLogDir(auditDir);
    }
    QString error;
    if (!runtime.start(instance, source, &error)) {
        arp::front::logError(error);
        return arp::core::kExitFailure;
    }
    // 从数据库装载时跟库的配置版本：在线改了端口、点、调度转发、五防的表，按端口重装，不用重启前置。
    if (fromDb) {
        QString watchError;
        if (runtime.watchConfiguration(dbIni, &watchError)) {
            arp::front::logInfo(QStringLiteral("跟库的配置版本，改了配置按端口重装"));
        } else {
            arp::front::logError(
                QStringLiteral("不跟库的配置版本，改了配置要重启前置：%1").arg(watchError));
        }
    }
    // 附着成功且端口驱动都已创建后，按约定打印一行 ARP_READY，launcher 据此判断就绪。
    printUtf8(stdout, QStringLiteral("ARP_READY\n"));
    arp::front::logInfo(QStringLiteral("运行，实时库 %1，通道 %2 个，调度转发 %3 个")
                            .arg(instance)
                            .arg(runtime.channelCount())
                            .arg(runtime.forwardChannels().size()));
    if (runForMs > 0) {
        QTimer::singleShot(static_cast<int>(runForMs), &app, SLOT(quit()));
    }
    const int code = app.exec();
    runtime.stop();
    arp::front::logInfo(QStringLiteral("退出"));
    return code;
}
