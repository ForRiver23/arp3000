// arp_scada：SCADA 运行进程。附着实时库，消费四遥队列，判断结果入库，处理遥控。
// 收到退出信号或 --run-for-ms 到时收尾退出。实例名与数据库配置都由命令行给，不写死站名。

#include "scada_process.h"

#include "arp/core/build_info.h"
#include "arp/core/service_plugin_api.h"
#include "arp/core/stop_signal.h"
#include "arp/core/text.h"

#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFileInfo>
#include <QSettings>
#include <QStringList>

#include <cstdio>

namespace {

const char kProgramName[] = "arp_scada";

// QCommandLineParser::showHelp 按本地编码写出，中文会乱码。这里自己按 UTF-8 写。
void printUtf8(FILE *stream, const QString &text)
{
    const QByteArray bytes = text.toUtf8();
    std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream);
}

}  // namespace

extern "C" ARP_SERVICE_PLUGIN_EXPORT int arp_service_run(int argc, char *argv[])
{
    arp::core::setupConsoleUtf8();
    QStringList rawArgs;
    for (int i = 0; i < argc; ++i) {
        rawArgs.append(QString::fromUtf8(argv[i] != nullptr ? argv[i] : ""));
    }
    int qtArgc = argc;
    QCoreApplication app(qtArgc, argv);
    QCoreApplication::setApplicationName(QString::fromLatin1(kProgramName));

    QCommandLineParser parser;
    parser.setApplicationDescription(QCoreApplication::translate(
        "main", "arp3000 SCADA 运行进程：消费实时库四遥队列，事件入库，处理遥控。"));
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
        QStringLiteral("spool-file"),
        QCoreApplication::translate("main", "未写入库的事件落地文件；缺省放在数据库配置文件旁边"),
        QStringLiteral("file")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("local-config"),
        QCoreApplication::translate("main", "本机配置文件（ini）：[manual] 节的 alarm、keep、file"),
        QStringLiteral("file")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("run-for-ms"),
        QCoreApplication::translate("main", "运行指定毫秒后退出，0 表示直到收到退出信号"),
        QStringLiteral("ms"),
        QStringLiteral("0")));
    parser.addOption(QCommandLineOption(
        QStringLiteral("redundant"),
        QCoreApplication::translate("main",
                                    "双机冗余模式：角色未定或租约过期时一律按备机排空队列，不出事件不执行遥控")));
    if (!parser.parse(rawArgs)) {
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

    arp::scada::ScadaOptions options;
    options.instance = parser.value(QStringLiteral("instance"));
    options.dbConfigPath = parser.value(QStringLiteral("db-config"));
    options.redundant = parser.isSet(QStringLiteral("redundant"));
    options.spoolPath = parser.value(QStringLiteral("spool-file"));
    if (options.spoolPath.isEmpty()) {
        options.spoolPath = QFileInfo(options.dbConfigPath).absolutePath()
                            + QStringLiteral("/arp_scada_spool.json");
    }
    // 人工置数与封锁的本机配置。缺省：不产生告警、重启后保持、记录放在数据库配置文件旁边。
    options.manualPath = QFileInfo(options.dbConfigPath).absolutePath()
                         + QStringLiteral("/arp_scada_manual.json");
    const QString localConfig = parser.value(QStringLiteral("local-config"));
    if (!localConfig.isEmpty()) {
        if (!QFileInfo::exists(localConfig)) {
            std::fprintf(stderr, "%s: %s: no such file\n", kProgramName,
                         localConfig.toUtf8().constData());
            return 2;
        }
        QSettings settings(localConfig, QSettings::IniFormat);
        settings.setIniCodec("UTF-8");
        options.manualAlarm = settings.value(QStringLiteral("manual/alarm"), false).toBool();
        options.manualKeep = settings.value(QStringLiteral("manual/keep"), true).toBool();
        const QString file = settings.value(QStringLiteral("manual/file")).toString();
        if (!file.isEmpty()) {
            options.manualPath = file;
        }
    }
    bool runOk = false;
    options.runForMs = parser.value(QStringLiteral("run-for-ms")).toLongLong(&runOk);
    if (options.instance.isEmpty() || options.dbConfigPath.isEmpty() || !runOk
        || options.runForMs < 0) {
        std::fprintf(stderr,
                     "%s: --instance and --db-config are required, --run-for-ms needs an "
                     "integer >= 0\n",
                     kProgramName);
        return 2;
    }

    arp::core::installStopHandler(&arp::scada::ScadaProcess::requestStop);
    arp::scada::ScadaProcess process(options);
    return process.run();
}
